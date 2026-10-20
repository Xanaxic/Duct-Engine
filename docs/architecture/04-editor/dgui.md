---
id: dgui
layer: 8
title: DGUI
status: v1
path: engine/ui/dgui/
group: editor-ui
cmake_targets: [duct_dgui]
depends_on: [core, ui-theme, ui-runtime]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L8: DGUI

## 职责

`duct_dgui` 是 editor UI 的唯一 native drawing facade。它把 Dear ImGui/native substrate
封装为 Duct-owned frame/window/context、geometry、style、canvas 和 semantic widgets。
产品代码只看 DGUI frame/context/canvas/scope 类型，不看 `UiDrawContext`、ImGui context、draw
list、font pointer、raw texture id 或 native flags。

## 分层

```text
imgui_backend  ->  ui_runtime  ->  dgui  ->  editor_widgets  ->  surfaces/panels/app
 native/GPU        theme/icon       frame/   semantic         workflow/IO
                   service          canvas
```

- backend 是 native/GPU/context owner；DGUI 不创建或销毁它。
- backend 可以在显式 Required policy 下把同一 DGUI/ImGui frame 投影到多个 native viewport；
  DGUI 不创建 Window、presentation target、viewport ID 或 supplemental owner，也不决定何时启用。
- runtime 是 theme/icon/texture service owner；DGUI frame/context 每帧按值捕获
  `UiDrawContext` 的 Duct-owned service 指针集合，避免上层保存 draw context 生命周期补丁。
- widgets 负责可复用控件的语义映射；surface/panel/app 负责页面、状态、命令和 IO。
- DGUI 不依赖 editor framework、panels、application 或 labs。

## 当前公共合同

- `Runtime::BeginFrame(...)` / `Frame::End()` 是每帧语义边界；frame token 不能跨帧复用。
- `Runtime` 在首个 frame 为当前 lifecycle 分配进程内单调且不回绕的 generation，`Reset()`
  使该 generation 失效。generation 空间耗尽返回 `PoolExhausted`，禁止以 native context 地址作为
  lifecycle identity，因为 allocator 可以在 backend rebuild 后复用同一地址。
- `NumberEdit` 在 Runtime 内持有活动数字字段的 raw、按下值与文字缓冲；每个 native item 独立，
  字段消失、帧中止或 Reset 后释放。3 logical px 阈值区分点击输入和横向拖动；Shift 只改变后续速率，
  Ctrl 从 raw 派生吸附值。文字编辑复用 native input 的键盘、剪贴板、选择和 Tab 导航。
  返回 typed 开始/更新/提交/取消事实，产品层继续拥有回滚与 Undo；外观属于 `editor_widgets::NumberField`。
- `DockRuntime` 以 opaque host/pane/node identity 管理独立消费者的 docking lifecycle，并在
  transaction copy 上校验 topology 后提交；正式 Editor Workspace 不调用该设施，产品状态只保存到
  `editor_workspace.json`。
- `DockRuntime` 可在已 materialize 且包含多个 native Tab 的 leaf 上提交 leading accessory；
  该 seam 只保留 Tab 栏几何、绘制批准的控件状态并返回 typed interaction，不解释整组拖拽，
  也不得直接产生 topology event 或布局事务。
- `WindowScope` 负责 Normal/Modal/Child window 的 RAII 开始/结束，窗口 placement 和
  behavior（包括无导航的全屏 custom-chrome root）以 Duct-owned descriptor 表达；普通 Popup
  同样通过 descriptor 明确 no-move/no-title/no-saved-state 等 host 行为，不由产品层传 native flags。
- `InputState::pointerPositionValid` 使用原生鼠标位置有效性判定，`applicationFocused` 表达应用焦点；
  有限浮点值本身不代表有效位置。产品按这些事实结束失效手势，不直接读取 native sentinel。
  Middle/secondary pointer transitions 及 F/Space/方括号键查询供 Profiler
  的平移、事件定位与焦点内快捷键使用；查询不转移输入所有权，也不创建新的 widget 入口。
- `WindowScope::BeginPointerPreview` 在活动 frame 中借用一个固定 screen-space 矩形，显示
  不接收输入、不抢焦点、置顶且无持久化的指针预览。Required multi-viewport 路径为它保留独立
  viewport，跨 Primary、Floating Tool Window 与桌面时持续绘制；窗口与 target 生命周期由
  backend 的辅助窗口流程管理。结束 scope 恢复来源 canvas；停止逐帧提交后正常回收窗口。
- `AuxiliaryHostWindowScope` 用 stable ID、初始 placement、minimum 与 chrome inset 表达受管
  Floating Tool Window；它强制独立且无系统装饰的 viewport，只返回 typed viewport identity、DPI、
  active/focused/close 和逻辑 geometry。Host 可接收一次显式 placement request，并报告 monitor work area
  与 platform placement 是否已同步；初始位置仍只在首次使用时生效。Window、native handle、chrome policy
  与关闭事务仍由 backend/产品 Host owner 管理。
- `Context` 只能从活动 `Frame` 借用，提供 role/metric；`Canvas` 也只能从活动
  `Frame` 创建并绑定其 serial、native window 与 draw list。`ValidateActiveCanvas()` 在绘制前
  校验这三者仍然一致。进入 popup / modal / child 后 CurrentWindow 会变，必须在那个 native
  window scope 内重新 `Canvas::Create`，不得把父窗口 canvas 带进子窗口绘制。clip scope 在
  Begin 时捕获 bound draw list，Close/Abort 必须对同一 list 执行 Pop，不得改用当时的 current
  window draw list。Canvas 负责 bespoke surface 所需的 geometry draw、font
  binding、opaque texture、受控 hit-target 和 clip RAII scope；control、layout、popup/modal/child
  scope 与键盘查询由 `dgui_controls` 提供，并返回 `Result` / typed result，不允许裸
  `void`/`bool` native-style escape。上层不得手动 Push/Pop、Begin/End 或读取 native
  last-item 状态。
- `Context` 的 public semantic seam 只提供颜色、字体、metric 和 icon-role 校验；完整
  `UiDrawContext` 只能由 `engine/ui/dgui/internal/` 的 DGUI access seam 读取。产品、surface、
  widget 和 public facade 不取得 raw theme/icon/texture-policy 资源，也不存在 public `Ui()`
  逃生口。`dgui::detail::BuildContext()` 在 context/frame 激活前验证完整 `ScaleEnvironment`，失败时
  显式返回带 DGUI context/frame 语义的错误，并留下 no active frame。
- `Context::LayoutScale()` 是活动 frame 内把 `ScaleEnvironment` 投影为 `LayoutScale` 的唯一
  DGUI seam。surface 和 widget 只能向下传递这个 typed value，不得重新读取 settings、查询平台 DPI、
  保存第二份比例或在描述对象里补 `1.0F`。不依赖活动 frame 的纯布局/codec 入口必须由产品 owner
  显式传入同一个 `LayoutScale`。
- `Key` / `KeyPressed` 只暴露 backend-neutral 按键事实，并显式控制 repeat；
  `InputState` / `QueryInputState` 暴露文本输入占用、修饰键、screen-space pointer
  position/delta 与单帧 scroll delta；scroll delta 是 backend-neutral 输入量，不随 DPI 缩放。
  DGUI 不解释编辑器快捷键、拖拽或滚动行为，工具选择和命令分发由 Workbench 拥有。
- `ObserveInputScope` 在实际 native window 的 clip / hover / pointer 状态下记录作用域身份、宿主与
  焦点请求。`QueryPointerHover` 复用相同的 clip 与原生窗口/弹出层 hover 裁定，供视口拾取使用，
  不创建会占用 active item 的 hit target。被禁用的作用域仍记录位置，避免模态临时阻断丢失
  Pane 记忆；hover 事实不授予产品动作权限。
  工作区 Pane 内容、Tab strip 和场景视口共用该观察合同：hover 按当前窗口 ClipRect 裁剪，
  排除 popup hierarchy；点击菜单项不向底下的 Pane 发出焦点请求。
  `Runtime::InputObservations()` 只属于当前 UI runtime 和已结束帧，在下一帧、abort 或 reset 清空。
  作用域不认识 Pane 注册、Workspace topology、资产或场景业务。
- `ConsumeItemKey` 使用刚提交控件的 native item identity 与 key owner，返回该控件的 Enter、
  Escape、Tab、历史方向键结果；控件需连续声明占用，让下一帧原生导航尊重其按键归属。Console
  与就地重命名沿此接口提交一次产品意图，不用 `KeyPressed` 再读全局业务快捷键。
- 模态默认 Enter / Escape 只属于最内层实际弹窗，活动文本控件优先；被接受的按键声明 native
  owner 并锁到释放。输入回执及分帧投递由 backend 负责，DGUI 不维护另一份原始事件队列。
- `PointerCursorShape` / `SetPointerCursorShape` 是 splitter 等 bespoke surface 使用的 typed
  host seam；产品层只选择 Duct-owned cursor 语义，不接触 native cursor enum，也不把 cursor 请求
  伪装成业务 intent。
- Canvas 的绘制层由 `CanvasLayer` 显式声明：`Window` 允许绘制与 hit-target，`Foreground`
  只允许绘制。clip scope 必须在创建它的同一绘制层、同一 bound draw list 上闭合；产品层不得取得
  或切换 native draw list。`DrawGizmo` / `DrawViewGizmo` 必须接收该 canvas，并提交到 canvas 绑定
  的 draw list。
- DrawGizmo 的缩放结果独立于显示矩阵：scaleDelta 传递从手势起点算起的有符号轴向增量；
  uniformScale 为 true 时表示倍率减一。显示矩阵的正数下限不截断轴向手势，领域层决定
  实体 Scale 的下限和多选变换。
- Canvas text primitive 以 `FontBinding::sizePx` 作为唯一实际逻辑字号；surface 不得把同一个
  opaque font handle 以另一个字号重采样。Canvas 不接受调用方字号参数；需要别的字号时选择对应
  `FontRole` 的 binding，surface 不再保留 `kFontBody = 11` 一类本地字号常量；
  DGUI 在 native draw boundary 只使用当前 `UiDrawContext::scale.framebufferScale` 把文字基线吸附到
  物理像素，禁止再次查询 native/global framebuffer scale。surface 不得先按逻辑整数取整，否则
  125% / 150% DPI 会把文字重新推回子像素位置。
- Canvas icon primitive 接受 typed `EditorIconRole` 与精确 packed tint，由 DGUI 在 native boundary
  内按 framebuffer scale × user scale 选择 icon 密度档，并按 framebuffer scale 把目标矩形吸附到物理像素；上层
  不得固定查询 1x variant，也不得再次取得 raw texture id 来重画同一图标。
- `Canvas::WrapText` 按已解析字体及正有限宽度插入换行，保留原文和已有换行，不拆 UTF-8 码点。
  它服务需要完整显示长标识符的现有 Tooltip recipe；`ElideText` 会丢弃文字，不能代替此布局职责。
  页面消费标准 Tooltip 的 `wrapTitle`，不自行分行或另画外壳；未启用换行的消费者保持原行为。
- Canvas 的 filled ellipse、cubic Bezier 与 filled convex polygon primitive 接受 Duct-owned
  点、半径、颜色、旋转、thickness 和 segment 参数；DGUI 在提交前拒绝非有限坐标、非正
  半径/线宽、非法 segment、少于三个顶点及非严格凸序列，上层 graph/preview surface 不接触
  native draw list。
- `WithAlpha` is the unique packed-alpha helper on canvas colors. `IsFiniteRect` /
  `IsFiniteNonEmptyRect` / `ContainsPoint` / `InsetRect` / `CenterInRect` / `AlignInRect` are the
  unique geometry helpers in `dgui_layout`; `ContainsPoint` is the half-open hit-test primitive
  (finite rect and point, `min` inclusive `/ max` exclusive). `ColumnLayout` / `Column` is an
  ephemeral, pure-Rect vertical cursor:
  `Column` accepts only finite, non-inverted input (zero extent is valid); `Take` accepts finite,
  non-negative heights within the remaining height, returns the top slice, and advances only on
  success; `Remaining()` returns the unsliced rect without pixel snapping. Callers must not keep
  local copies or add a retained/product layout state around it. `RowLayout` / `Row` is the
  matching horizontal cursor for toolbars and control strips: `Take(width)` returns a full-height
  slice and advances, `Skip(gap)` advances without a slice. Row input is a precondition
  (`DUCT_ASSERT`), not a runtime `Result`; the row does not clip, and the caller owns overflow.
  Grid/Flex/constraint solving stays out of `dgui_layout`.
- `ResolveStyle()` is the unique mapping from authored `MetricRole` into `Metrics`.
  Callers that already have `Context` must read `Style().metrics` instead of duplicating
  those formulas. Current mapping: `ItemSpacing` → `grid` / `padSm` / `gapSm`; `PanelPadding` →
  `padMd`; `BorderRadius` → `radiusSm` (and derived `radiusXs/Md/Lg`); `BorderWidth` → `border`;
  `RowHeight` → `rowHeight`; `ControlHeight` → `controlHeight`; `SectionSpacing` → `gapMd`;
  `ToolbarPadding` → `toolbarHeight = RowHeight + 2×ToolbarPadding`. Canvas panel rounding
    reads `Style().metrics.radiusSm` (user visual approval 2026-08-13); surfaces do not keep a
    local `kPanelRounding`. Modal and
  scrollbar rounding 6 stay Recipe, not a new Foundation radius tier. `DockTabPadding` stays
  on the Dock theme path until Dock unfreeze. Do not add a third token table.
- `MakeSrgbDeltaOverlay` 是批准过的 sRGB8 明暗带算法，只负责可复用颜色计算；它不决定 divider、
  panel 或 Inspector 的使用范围，视觉语义仍由上层 widget 明确选择。
- `TextInputDesc` 保留调用方提供固定缓冲区的兼容合同；需要无业务容量上限的单行文本时使用
  `DynamicTextInputDesc`，由调用方拥有 `std::string`，DGUI 在 private native callback 中同步扩容。
  两者通过同一个 `TextInputFontSource` 选择 semantic font role 或精确 opaque font binding；默认仍为
  `Ui` role。显式 binding 必须在当前 atlas 中有效并携带正的有限像素尺寸，失效时返回错误，禁止静默
  回退到 theme font。
  vcpkg 的 Dear ImGui 必须启用 `wchar32`，避免编辑非 BMP Unicode code point 时损坏 UTF-8 数据；
  字体图集是否包含对应显示字形是独立的 presentation 能力。上层不得通过预分配超大 C buffer 或
  直接调用 native input API 模拟动态输入。
- `Canvas::CreateForActiveWindow()` 把已有 canvas 的 frame/layer 绑到当前 native 窗口（例如刚
  `Begin` 的 popup）。这不是新控件。产品命令菜单在 popup 内绘制时走这条路径。
- `PopupDesc::anchor` 配合显式 `initialSize` 将弹层约束到调用窗口的 platform viewport；
  在其 work rect 内优先向下、空间不足时向上放置并收进边界。不会因靠近屏幕边缘而创建新的平台窗口。
  未指定 anchor 的已有弹层继续使用原来的 placement。原生 viewport 身份不向 widget 暴露。
- `Canvas::AddTriangleFilledMultiColor` 提供逐顶点颜色三角形；`HitTarget` 可限定圆环命中区域，
  保留按下后的原生 capture，供色相环使用。颜色含义、布局与 HSV 换算由 editor_widgets 拥有。
- `FloatEdit` 接受语义字体或 opaque font binding 与小数精度，记录真实输入矩形；
  dragStep 为正时使用原生拖拽，Ctrl-click / 双击进入精确输入；为零时直接文本输入。
  原生焦点、编辑和失焦状态以 interaction result 返回，预览事务由产品拥有。
- `NumberEdit` 的 `inputGeneration` 是调用方外部取消事实，不是属性值版本。
  世代变化时结束该字段的 native input 与 raw/buffer，会话消失后不发 Update/Commit；
  默认值保持普通 NumberField/颜色通道的既有用法。DGUI 不持有 Scene 或 CommandStack。
- `MenuScope` / `MenuItem` 接受显式 semantic font role；默认 `Ui` 只保留兼容语义。它们是
  DGUI host primitive，不是 Editor 命令菜单 recipe。正式命令菜单由 `editor_widgets::CommandMenu`
  拥有：`PopupScope` 只做 overlay 宿主，行、勾选槽、chevron 和分隔线在 popup canvas 上绘制，
  底板使用 `SurfaceChrome` / `SurfacePopupBorder`。产品 composition 不得直接 Push/Pop native style、
  调用 `MenuItem` / `BeginMenu`，或依赖当前 native font。`OpenPopup` / `ClosePopup` / `IsPopupOpen`
  是 popup overlay 的 host seam；`ClosePopup(id)` 按当前 window 的 native id 关闭该层及其上叠层，
  未打开时成功返回。
- `dgui::Button` / `IconButton` 是仍有正式 ImGui-layout recipe 消费的 semantic primitives；
  返回 `Result` 和本帧交互结果。零消费者的 `StatusBadge` / `DenseRow` / `Card` /
  `SidebarItem` / `SearchBox` 已在 UL-13 删除，不保留“将来用”的 cursor API。
- `InteractionResult` is the unique per-frame hit/hover/pressed/focused fact.
  `ResolveButtonInteractionState()` is the unique visual interpretation
  (Disabled > forcedState > Pressed > Hovered > Selected > Idle). Callers must not keep a
  second Idle/Hover/Press enum. `ToolRail` hover/press chrome reads `Style`
  (`CardHover` / `Inset`) from that state; selected stripe stays a ToolRail recipe.
- Ordinary editor Tab chrome is `editor_widgets::Tab` (`context + canvas + rect + Id`).
  Workspace drag/overflow/context menu stay on `WorkspaceTabStrip`. Dock tabs stay frozen.
- Ordinary editor PanelHeader chrome is `editor_widgets::PanelHeader` (`context + canvas + rect + Id`).
  Hierarchy tabs, Console/Asset toolbars, and Work Tray strips are not this family.
- Ordinary editor action buttons are `editor_widgets::Button` (`context + canvas + rect + Id`).
  Catalog regional kinds stay separate. `dgui::Button` is the ImGui-layout primitive, not the canvas owner.
- Ordinary canvas scrollbars are `editor_widgets::Scrollbar`. DGUI only supplies canvas drawing and
  `InteractionResult`; surface overflow, wheel policy and typed scroll intent remain above DGUI.
- `Frame::ObserveSemanticTarget()` 是 dev/tooling 使用的单目标、单帧 geometry probe；
  `Canvas::HitTarget` 可记录实际 logical hit rect，`ChildScope` 可记录 native vertical
  scrollbar thumb rect。thumb geometry 使用当前 native window 的 scrollbar frame、content/visible
  size、scroll position 与 style minimum grab size，不由产品层估算。probe 不拥有跨帧状态，未绘制的
  target 通过 query 返回显式错误；产品 interaction 仍只走正常 DGUI input path。
- `Frame::DrawMainViewportResizePresentation()` 是全 client viewport、foreground z-order 的实色
  resize presentation seam。它接受 Duct-owned label/color 描述，要求 opaque background，
  使用 theme 的 `ResizePresentation` font binding 及其逻辑字号，并要求 active frame、有效 main viewport 且所有 DGUI window scopes 已
  关闭；它不拥有 resize 状态、事件分类、
  平台选择或产品 workflow。当前正式消费者是 Linux SDL custom chrome 下的 `ProductUiHost`。
- DGUI public headers 只暴露 Duct-owned types；native headers 仅允许出现在 `duct_dgui` private
  implementation。raw style stack 只有 `internal/dgui_native_style.cpp` 可以操作，raw item
  interaction 只有 `internal/dgui_native_interaction.cpp` 可以读取。该所有权由
  `tools/check_ui_architecture_boundaries.py` 执法。

## 当前 v0 Typed Dock Runtime 合同

本节描述 **当前已实现** 的 Dock 合同，不代表批准后的 Workspace 产品 SSOT。当前 runtime 确实从
native tree/window membership capture semantic topology，并支持 host-scoped opaque layout blob；正式
Workspace 也仍会消费这些 observation。这个事实在目标迁移完成前不能被文档抹掉。

正式 Workspace 通过 typed host/pane runtime 使用 Dear ImGui docking：

- opaque `DockHostId`、`DockPaneId`、`DockSemanticNodeId`；
- host/pane RAII scope 和 pane content rect；
- `DockHostDesc::capabilities` 分离 `UserSplit` 与 `NativeTabExtraction`。后者只表示 native tab 可暂时
  离开当前 node，不表示产品接受永久浮动。每个 typed host 仍以独立 native window class 隔离；
- `DockHostDesc::splitResize` 是窄的 native child-splitter 交互下限：以 logical px 输入并只在用户实时
  拖动 splitter 时投影到 native style。它不是 pane catalog minimum、outer-region constraint 或持久化
  topology 规则；host 被窗口缩放到不足空间时允许合法欠尺寸。Panels/Utilities 等外部尺寸仍由产品 shell
  求解；
- native docking 只处理同一 host 内的 tab reorder、允许的 split/merge/collapse 和 active tab。host
  capability 与 window class 在 native dock builder、dockspace flags 和 pane window class 三处一致投影；
  unclassed window 和不同 host class pane 不得进入该 host；未声明 `NativeTabExtraction` 的 host 使用
  native no-undocking policy；
- semantic topology snapshot/event，包括 dock/undock/move/collapse/focus/visibility。每次 capture 以
  当前 native tree 和 window membership 为事实源重建 semantic/native binding；上一份 binding 只作为
  节点形状兼容时的身份提示，不作为存活拓扑。native tab drag 期间 runtime 在 private state 中锁存
  source/target pane 及其 semantic leaf；merge 后即使 Dear ImGui 删除 child 并把目标内容提升到 parent
  native ID，合并 leaf 仍继承稳定 target pane 的 semantic identity，split/root identity 不得被重解释成
  populated leaf。Dear ImGui 分阶段提交 dock 操作期间，如果 tree、tab bar 和 window membership 尚未形成
  可验证快照，runtime 返回成功并保留上一份稳定 snapshot，下一帧继续自然收敛；
- settled native capture 统一经过 `dgui::CanonicalizeDockTopology()`：删除非 persistent 空 leaf、递归收折只剩
  一个 child 的 split，并保留产品 topology 明确声明的 persistent Documents leaf。若 canonical topology 与
  native tree 不同，DGUI 立即裁剪失效 binding，并在下一次 `BeginHost` 从产品提交的 semantic topology 延迟
  rematerialize；active drag 或 `rawFloating` 过渡期间禁止该清理；
- `dgui::InsertDockPaneRelative()` 是与移除/收折对称的纯 semantic topology mutation：调用方提供新 pane、
  已存在 sibling pane 以及 Tab 或相对 Split 描述，DGUI 在 transaction copy 上完成 leaf 插入/包裹、事件 diff
  和完整验证。DGUI 不解释 Editor Pane instance、return anchor、region preset 或产品恢复策略；
- pane presentation 显式分为 `Hidden`、`Transitioning`、`Ready`。native geometry、viewport 或 DPI 尚未
  materialize 时是 `Transitioning`，不是错误；有限的 zero-extent content rect 是合法 `Ready` 输入，
  pane-local surface 必须自行 totalize narrow/zero geometry；
- current-frame geometry 和 typed platform viewport identity；
- `DockPaneDesc::requestFocus` 是一次提交的 typed focus 请求；产品 owner仍负责 active pane/tab 状态，
  DGUI 只在对应 native pane Begin 时请求 focus；
- host-scoped opaque layout capture/restore；
- capture 以 pane 所属 native tree 的 root 是否仍为当前 typed host 判定 dock membership；抽出的 loose
  window 或 detached native dock-node root 统一报告为 `rawFloating`。DGUI 不决定该状态能否提交，也不在
  当前路径创建 Tool Host；

Host/pane 与 nested DGUI scope（Child、Style、Popup、Group、Id、Menu、Tree、Window、Clip、
Auxiliary）的显式 `End()` 保持严格且可失败；析构与 move-overwrite 只执行 no-throw rollback。dock
host/pane 把 cleanup failure 延迟到下一次 `BeginHost`；普通 nested scope 把第一个失败记在 Runtime
上，由随后的 `Frame::End()` 返回——栈上仍有残留时也优先交出该槽，帧保持 active、栈不动，交给
`Abort()` 收摊；没有槽才报 open scopes。`Frame::Abort()` 丢弃该槽。帧已经 Abort/失效时析构只松手，
不记新错误。RAII cleanup 不得调用 `terminate`，所以 surface/UI frame 错误仍能进入 Editor 的
abort-current-frame、保留上一帧并显示错误横幅的恢复路径。`Frame` 漏调用 `End()` 仍是 contract
violation。

所有 Dear ImGui docking/internal API 继续限制在 DGUI `.cpp`；DGUI public header 以及更上层不得暴露
`ImGuiID`、`ImGuiViewport`、`ImGuiDockNode` 或 native payload结构。DGUI 拥有 pane dock tree/native
geometry，不拥有 Workspace instance/tab order、Window Host close workflow、产品 persistence schema 或
domain action。

空 leaf、单 child split、持久 Documents drop target 等 collapse policy 由 DGUI topology domain 统一
canonicalize，并以产品 semantic preset 的 persistent 声明为准，不能依赖 undocumented native cleanup。
产品 shell 的固定种子 property 门以
4,096 组 host extent/UI Scale/shell state 验证有限、非负、无重叠 geometry；DGUI 不复制该 outer-layout
公式。native docking 回归门通过 ImGui 的真实 drag payload 覆盖 native tab-bar 双向
extraction/regroup 后目标 leaf identity、same-host split、canonical rematerialization、redock、
cross-host reject 与 100/125/150% logical splitter floor；测试不得用直接改 semantic snapshot 代替用户操作。

## 与产品布局的边界

产品布局以 `editor-workspace-runtime.md` 为准。DGUI dock runtime 可以画 Tab、分割条和命中，也可以
回报指针、拖动、焦点和几何；不能把 native tree 写成产品布局，也不能把 DockNode / ImGuiID / ini /
blob 送进布局文件。

当前正式路径仍在消费 Region Host 与 capture/restore。替换产品布局时整段改掉，不保留 blob 双读。

因此，“当前 native capture 是事实源”与“目标产品 topology 是 SSOT”是明确的迁移前后关系，不是两套
合同同时生效。

## Native host 依赖账

Dear ImGui 在本模块中是 host，不是产品 widget 真相源。哪些文件 include `imgui.h` 以
`engine/ui/dgui/` 源码为准。`imgui_internal.h` 只允许出现在 `dgui_auxiliary_host_window.cpp`、`dgui_controls.cpp`、
`dgui_dock_runtime.cpp`、`dgui_frame.cpp`、
`dgui_scoped_dock_layout.cpp`、`internal/dgui_native_style.cpp` 与
`internal/dgui_native_window.h` 七处出现。不存在 `dgui_dock_layout_service.cpp`。依赖按六类处理：

| 类别 | DGUI owner | 处置 |
|------|------------|------|
| Draw primitive | canvas/draw/gizmo private implementation | **必要保留**；是 Duct canvas 的 host 提交底座 |
| Style translation | `internal/dgui_native_style.cpp` | **已集中**；值只来自 Duct theme/descriptor，style stack 只负责翻译与配对回收 |
| Item interaction | `internal/dgui_native_interaction.cpp` | **已集中**；统一映射到 `InteractionResult`，不建立平行 active/focus 状态机 |
| Layout/measurement | frame/canvas/controls private implementation | **受控保留**；只向上返回 Duct geometry/result，不把 native type 暴露给产品层 |
| Docking | dock layout service/frame/native window seam | **已知锁定**；保留 host docking，不自研替代品 |
| Text input/IME | controls/widgets private implementation | **已知锁定**；保留 host selection/cursor/clipboard/IME，不以固定缓冲或自制输入法替代 |

产品视觉的唯一真相源是 Duct theme token 与 Duct-owned descriptor。`GetStyle()` 仅保留一处，
用于观测 native scrollbar 的实际 minimum-grab geometry，不得据此决定产品颜色、间距或圆角。
所有 public draw/result 错误合同继续保留：inactive frame/window、stale font/texture、invalid
geometry 仍必须显式返回 `Err`。

Native header 边界采用默认拒绝：生产树只有 `engine/ui/dgui/**`、
`engine/ui/imgui_backend/**` 与三份点名认证 lab render-path 文件可直接使用 native UI；
owner 单测和点名 GPU integration test 是测试例外。DGUI 顶层六个 `imgui_internal.h`
implementation 依赖仍是未来可收紧项，但不是 public 泄漏，也不得为了目录外观重写 docking。

## 非职责

- 不拥有 backend context、RHI device、window、swapchain、font atlas 或 GPU texture lifetime。
- 不拥有 multi-viewport activation、aux close/redock、target failure 或 mixed-DPI font rebuild 产品策略；
  Project Manager 保持 `MultiViewportPolicy::Disabled`，正式 Editor 由 `ProductUiHost` 显式选择
  `Required`。DGUI 只提供受管 host scope，不能通过默认值或 native docking 暗中创建第二套产品状态。
- 不拥有 Project Manager、Content Browser、Inspector、Console、settings workflow 或持久化。
- 不提供旧 gallery、theme gallery、visual-budget/effect compatibility surface；UI0 已移除旧
  DGUI Lab、tool-shell reference、旧 effects/visual-budget API。
- 不使用 silent fallback；缺 theme/icon/font/texture、invalid geometry、invalid frame order
  都显式返回 `Err`。

## 生命周期与验证

```text
backend.BeginFrame
  -> runtime.CreateDrawContext
  -> Frame::Begin
  -> WindowScope / widgets / Canvas
  -> optional main-viewport resize presentation
  -> Frame::End
  -> backend.EndFrame / Render
```

engine unit tests 覆盖 DGUI frame/layout/style/draw/widget contracts；正式 Editor 与 Project Manager
共同消费 `EditorGraphite` runtime tokens，boundary checker 强制 production editor 不得直接调用
native UI。开发 scenario 只提供确定性交互/截图输入，不提供另一套 style 或 golden-image 权威。

## 设计决策

DGUI 是“谁能画 native UI”的唯一答案，而不是又一套页面状态层。`Canvas` 让正式产品 surface
在 Duct-owned 几何与语义主题合同上绘制，同时把 draw list、popup、text input、font atlas 和 texture
conversion 锁在 DGUI 内部；这让后续替换 native substrate 不需要重写产品 workflow。历史 preview
截图不参与 DGUI contract。
