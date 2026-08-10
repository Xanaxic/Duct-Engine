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

- `DguiRuntime::BeginFrame(...)` / `DguiFrame::End()` 是每帧语义边界；frame token 不能跨帧复用。
- `DguiRuntime` 在首个 frame 为当前 lifecycle 分配进程内单调且不回绕的 generation，`Reset()`
  使该 generation 失效。generation 空间耗尽返回 `PoolExhausted`，禁止以 native context 地址作为
  lifecycle identity，因为 allocator 可以在 backend rebuild 后复用同一地址。
- `DguiDockspaceHandle` 是当前 DGUI generation 与 host frame 内的 opaque capability。
  `ApplyBuiltInLayout` / `ResetLayout` 必须同时接收活动 `DguiContext`，并校验 runtime generation、
  host frame serial 与 native context；旧 generation、旧 frame 或其他 context 的 handle 必须显式
  返回 `InvalidData`。pending native dock layout 也绑定同一 runtime generation，不能泄漏到重建后的
  context。
- `DguiWindowScope` 负责 Normal/Modal/Child window 的 RAII 开始/结束，窗口 placement 和
  behavior（包括无导航的全屏 custom-chrome root）以 Duct-owned descriptor 表达；普通 Popup
  同样通过 descriptor 明确 no-move/no-title/no-saved-state 等 host 行为，不由产品层传 native flags。
- `DguiAuxiliaryHostWindowScope` 用 stable ID、初始 placement、chrome inset 与 taskbar policy 表达受管
  Workspace/Tool host；它强制独立且无系统装饰的 viewport，只返回 typed viewport identity、DPI、
  active/focused/close 和逻辑 geometry。Window、native handle、chrome policy 与关闭事务仍由 backend/产品
  Host owner 管理。
- `DguiContext` 只能从活动 `DguiFrame` 借用，提供 role/metric；`DguiCanvas` 也只能从活动
  `DguiFrame` 创建并绑定其 serial。Canvas 负责 bespoke surface 所需的 geometry draw、font
  binding、opaque texture、受控 hit-target 和 clip RAII scope；control、layout、popup/modal/child
  scope 与键盘查询由 `dgui_controls` 提供，并返回 `Result` / typed result，不允许裸
  `void`/`bool` native-style escape。上层不得手动 Push/Pop、Begin/End 或读取 native
  last-item 状态。
- `DguiKey` / `KeyPressed` 只暴露 backend-neutral 按键事实，并显式控制 repeat；
  `DguiInputState` / `QueryInputState` 暴露文本输入占用、修饰键、screen-space pointer
  position/delta 与单帧 scroll delta；scroll delta 是 backend-neutral 输入量，不随 DPI 缩放。
  DGUI 不解释编辑器快捷键、拖拽或滚动行为，工具选择和命令优先级仍由产品 surface 拥有。
- `DguiPointerCursorShape` / `SetPointerCursorShape` 是 splitter 等 bespoke surface 使用的 typed
  host seam；产品层只选择 Duct-owned cursor 语义，不接触 native cursor enum，也不把 cursor 请求
  伪装成业务 intent。
- Canvas 的绘制层由 `DguiCanvasLayer` 显式声明：`Window` 允许绘制与 hit-target，`Foreground`
  只允许绘制。clip scope 必须在创建它的同一绘制层闭合；产品层不得取得或切换 native draw list。
- Canvas text primitive 以 `UiFontBinding::sizePx` 作为唯一实际逻辑字号；surface 不得把同一个
  opaque font handle 以另一个字号重采样。保留的 expected-size overload 只用于验证 surface 的局部
  metric 与 binding 相等，不相等时返回 `InvalidData`，不会缩放绘制；
  DGUI 在 native draw boundary 只使用当前 `UiDrawContext::scale.framebufferScale` 把文字基线吸附到
  物理像素，禁止再次查询 native/global framebuffer scale。surface 不得先按逻辑整数取整，否则
  125% / 150% DPI 会把文字重新推回子像素位置。
- Canvas icon primitive 接受 typed `EditorIconRole` 与精确 packed tint，由 DGUI 在 native boundary
  内按 framebuffer scale × user scale 选择 icon 密度档，并按 framebuffer scale 把目标矩形吸附到物理像素；上层
  不得固定查询 1x variant，也不得再次取得 raw texture id 来重画同一图标。
- Canvas 的 filled ellipse、cubic Bezier 与 filled convex polygon primitive 接受 Duct-owned
  点、半径、颜色、旋转、thickness 和 segment 参数；DGUI 在提交前拒绝非有限坐标、非正
  半径/线宽、非法 segment、少于三个顶点及非严格凸序列，上层 graph/preview surface 不接触
  native draw list。
- `MakeSrgbDeltaOverlay` 是批准过的 sRGB8 明暗带算法，只负责可复用颜色计算；它不决定 divider、
  panel 或 Inspector 的使用范围，视觉语义仍由上层 widget 明确选择。
- `DguiTextInputDesc` 保留调用方提供固定缓冲区的兼容合同；需要无业务容量上限的单行文本时使用
  `DguiDynamicTextInputDesc`，由调用方拥有 `std::string`，DGUI 在 private native callback 中同步扩容。
  两者通过同一个 `DguiTextInputFontSource` 选择 semantic font role 或精确 opaque font binding；默认仍为
  `Ui` role。显式 binding 必须在当前 atlas 中有效并携带正的有限像素尺寸，失效时返回错误，禁止静默
  回退到 theme font。
  vcpkg 的 Dear ImGui 必须启用 `wchar32`，避免编辑非 BMP Unicode code point 时损坏 UTF-8 数据；
  字体图集是否包含对应显示字形是独立的 presentation 能力。上层不得通过预分配超大 C buffer 或
  直接调用 native input API 模拟动态输入。
- `dgui::Button`、`IconButton`、`StatusBadge`、`DenseRow`、`Card`、`SidebarItem`、
  `SearchBox` 是 semantic widgets；返回 `Result` 和本帧交互结果。
- `DguiFrame::ObserveSemanticTarget()` 是 dev/tooling 使用的单目标、单帧 geometry probe；
  `DguiCanvas::HitTarget` 可记录实际 logical hit rect，`DguiChildScope` 可记录 native vertical
  scrollbar thumb rect。thumb geometry 使用当前 native window 的 scrollbar frame、content/visible
  size、scroll position 与 style minimum grab size，不由产品层估算。probe 不拥有跨帧状态，未绘制的
  target 通过 query 返回显式错误；产品 interaction 仍只走正常 DGUI input path。
- `DguiFrame::DrawMainViewportResizePresentation()` 是全 client viewport、foreground z-order 的实色
  resize presentation seam。它接受 Duct-owned label/color 描述，要求 opaque background，
  使用 theme 的 `ResizePresentation` font binding 及其逻辑字号，并要求 active frame、有效 main viewport 且所有 DGUI window scopes 已
  关闭；它不拥有 resize 状态、事件分类、
  平台选择或产品 workflow。当前正式消费者是 Linux SDL custom chrome 下的 `EditorProductUiHost`。
- DGUI public headers 只暴露 Duct-owned types；native headers 仅允许出现在 `duct_dgui` private
  implementation。raw style stack 只有 `internal/dgui_native_style.cpp` 可以操作，raw item
  interaction 只有 `internal/dgui_native_interaction.cpp` 可以读取。该所有权由
  `tools/check_ui_architecture_boundaries.py` 执法。

## Typed Dock Runtime 合同

正式 Workspace 通过 typed host/pane runtime 使用 Dear ImGui docking：

- opaque `DguiDockHostId`、`DguiDockPaneId`、`DguiDockSemanticNodeId`；
- host/pane RAII scope 和 pane content rect；
- pane minimum/maximum 是 semantic topology 的固有属性：pane catalog 提供全局默认 minimum，
  每个 pane definition 可以覆盖；特殊产品策略（例如折叠后的 Work Tray 高度、Toolbox 固定宽度）
  以 semantic node axis override 表达。`DguiDockHostDesc` 和 `DguiDockPaneDesc` 不接受调用方每帧
  拼装的约束数组；约束必须随 topology capture/restore 一起保留；
- DGUI 从整棵 semantic topology 递归投影每个 split 的双子区 extent limits，并计入实际
  `DockingSeparatorSize`。一个 leaf/tab well 是一个 native resize region，因此 `BeginPane` 为该 leaf
  的所有 tab 提交同一份聚合约束：minimum 取最大值，maximum 取交集；合法 pane 在任意 tab merge 后
  出现空交集时，minimum 优先，maximum 收敛到 minimum。聚合结果再与沿正交 split 继承的等宽/等高
  semantic node override 合成，并在 native `Begin` 前调用 `SetNextWindowSizeConstraints`，把 splitter
  拖拽交给 Dear ImGui。host resize 时先把本帧 host extent 投影到 native root，再在
  `DockSpace` 布局前 clamp `SizeRef`，因此当前帧直接使用收敛后的布局输入；不篡改 `MousePos`、不猜
  native splitter ID、也不自行重排 native dock 子树；
- split 几何求解是 total clamp。令 `available = nodeExtent - DockingSeparatorSize`，两侧 nominal
  minimum 之和为 `S`：当 `available >= S`，effective minimum 等于 nominal minimum；否则两侧
  effective minimum 唯一地按 `available / S` 等比压缩，不允许其他优先级或启发式。在未压缩时，
  `effectiveMaximum(i) = min(nominalMaximum(i), available - effectiveMinimum(other))`；压缩时
  maximum 不参与。未 materialize geometry 和 semantic/native 瞬态未绑定只跳过本帧，不能成为
  UI frame `Err`；
- semantic topology snapshot/event，包括 dock/undock/move/collapse/focus/visibility。每次 capture 以
  当前 native tree 和 window membership 为事实源重建 semantic/native binding；上一份 binding 只作为
  身份提示，不作为存活拓扑。Dear ImGui 分阶段提交 dock 操作期间，如果 tree、tab bar 和 window
  membership 尚未形成可验证快照，runtime 返回成功并保留上一份稳定 snapshot，下一帧继续自然收敛；
- pane presentation 显式分为 `Hidden`、`Transitioning`、`Ready`。native geometry、viewport 或 DPI 尚未
  materialize，或当前 native pane extent 尚未达到约束时是 `Transitioning`，不是错误；产品层仍提交 pane
  chrome/tab，但只在 `Ready` 时调用要求完整几何的 surface；
- current-frame geometry 和 typed platform viewport identity；
- host-scoped opaque layout capture/restore；
- raw floating pane 归一化为产品管理的 Tool Host；
- Duct dock tab/splitter style，但不复制 Dear ImGui docking state machine。

Host/pane scope 的显式 `End()` 保持严格且可失败；析构与 move-overwrite 只执行 no-throw rollback，关闭
native/semantic scope 并把 cleanup contract failure 延迟到下一次 `BeginHost` 显式返回。RAII cleanup
不得调用 `terminate`，所以 surface/UI frame 错误仍能进入 Editor 的 abort-current-frame、保留上一帧并
显示错误横幅的恢复路径。

所有 Dear ImGui docking/internal API 继续限制在 DGUI `.cpp`；DGUI public header 以及更上层不得暴露
`ImGuiID`、`ImGuiViewport`、`ImGuiDockNode` 或 native payload结构。DGUI 拥有 pane dock tree/native
geometry，不拥有 Workspace instance/tab order、Window Host close workflow、产品 persistence schema 或
domain action。

空 leaf、单 child split、持久 Documents drop target 等 collapse policy 由产品 semantic preset 与 DGUI
topology facts 共同验证，不能依赖 undocumented native cleanup。固定种子 property/fuzz 门以 4,096 次
host resize、任意 splitter 拖拽、Work Tray 开合和 Workspace 切换验证每个 split：extent 有限且非负、
两侧之和与 available 在 `0.5f` 内一致、effective minimum/maximum 成立，并要求同一事件序列的逐帧
float 位模式完全一致。测试直接调用生产 `ResolveDguiDockSplitExtents`，不得复制约束公式。
另有 native docking 回归门通过 ImGui 的真实 dock request state machine 执行 split、tab merge、
undock、redock，并重复节点清理和 native ID 复用；测试不得用直接改 semantic snapshot 代替用户操作。

## Native host 依赖账

Dear ImGui 在本模块中是 host，不是产品 widget 真相源。当前 `engine/ui/dgui/**` 的 34 个
`.cpp/.h` 共 6,245 行、221 次 `ImGui::` 调用；14 个文件直接 include `imgui.h`，其中
`imgui_internal.h` 仍只在 `dgui_controls.cpp`、`dgui_dock_layout_service.cpp`、
`dgui_frame.cpp` 与 `internal/dgui_native_window.h` 四处出现。依赖按六类处理：

| 类别 | DGUI owner | 处置 |
|------|------------|------|
| Draw primitive | canvas/draw/gizmo private implementation | **必要保留**；是 Duct canvas 的 host 提交底座 |
| Style translation | `internal/dgui_native_style.cpp` | **已集中**；值只来自 Duct theme/descriptor，style stack 只负责翻译与配对回收 |
| Item interaction | `internal/dgui_native_interaction.cpp` | **已集中**；统一映射到 `DguiInteractionResult`，不建立平行 active/focus 状态机 |
| Layout/measurement | frame/canvas/controls private implementation | **受控保留**；只向上返回 Duct geometry/result，不把 native type 暴露给产品层 |
| Docking | dock layout service/frame/native window seam | **已知锁定**；保留 host docking，不自研替代品 |
| Text input/IME | controls/widgets private implementation | **已知锁定**；保留 host selection/cursor/clipboard/IME，不以固定缓冲或自制输入法替代 |

产品视觉的唯一真相源是 Duct theme token 与 Duct-owned descriptor。`GetStyle()` 仅保留一处，
用于观测 native scrollbar 的实际 minimum-grab geometry，不得据此决定产品颜色、间距或圆角。
所有 public draw/result 错误合同继续保留：inactive frame/window、stale font/texture、invalid
geometry 仍必须显式返回 `Err`。

Native header 边界采用默认拒绝：生产树只有 `engine/ui/dgui/**`、
`engine/ui/imgui_backend/**` 与三份点名认证 lab render-path 文件可直接使用 native UI；
owner 单测和点名 GPU integration test 是测试例外。DGUI 顶层三个 `imgui_internal.h`
implementation 依赖仍是未来可收紧项，但不是 public 泄漏，也不得为了目录外观重写 docking。

## 非职责

- 不拥有 backend context、RHI device、window、swapchain、font atlas 或 GPU texture lifetime。
- 不拥有 multi-viewport activation、aux close/redock、target failure 或 mixed-DPI font rebuild 产品策略；
  Project Manager 保持 backend Disabled，正式 Editor 的 Required opt-in 与辅助 host transaction 由产品
  Window Host runtime 负责，不能通过改变 DGUI 默认值暗中启用。
- 不拥有 Project Manager、Content Browser、Inspector、Console、settings workflow 或持久化。
- 不提供旧 gallery、theme gallery、visual-budget/effect compatibility surface；UI0 已移除旧
  DGUI Lab、tool-shell reference、旧 effects/visual-budget API。
- 不使用 silent fallback；缺 theme/icon/font/texture、invalid geometry、invalid frame order
  都显式返回 `Err`。

## 生命周期与验证

```text
backend.BeginFrame
  -> runtime.CreateDrawContext
  -> DguiFrame::Begin
  -> DguiWindowScope / widgets / DguiCanvas
  -> optional main-viewport resize presentation
  -> DguiFrame::End
  -> backend.EndFrame / Render
```

engine unit tests 覆盖 DGUI frame/layout/style/draw/widget contracts；正式 Editor 与 Project Manager
共同消费 `EditorGraphite` runtime tokens，boundary checker 强制 production editor 不得直接调用
native UI。开发 scenario 只提供确定性交互/截图输入，不提供另一套 style 或 golden-image 权威。

## 设计决策

DGUI 是“谁能画 native UI”的唯一答案，而不是又一套页面状态层。`DguiCanvas` 让正式产品 surface
在 Duct-owned 几何与语义主题合同上绘制，同时把 draw list、popup、text input、font atlas 和 texture
conversion 锁在 DGUI 内部；这让后续替换 native substrate 不需要重写产品 workflow。历史 preview
截图不参与 DGUI contract。
