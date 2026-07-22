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
  behavior 以 Duct-owned descriptor 表达。
- `DguiContext` 只能从活动 `DguiFrame` 借用，提供 role/metric；`DguiCanvas` 也只能从活动
  `DguiFrame` 创建并绑定其 serial。Canvas 负责 bespoke surface 所需的 geometry draw、font
  binding、opaque texture、受控 hit-target、typed text input/select result、style/popup/modal/child
  和 clip RAII scope；布局命令和键盘查询也返回 `Result` / typed result，不允许裸
  `void`/`bool` native-style escape。上层不得手动 Push/Pop、Begin/End 或读取 native
  last-item 状态。
- `DguiTextInputDesc` 保留调用方提供固定缓冲区的兼容合同；需要无业务容量上限的单行文本时使用
  `DguiDynamicTextInputDesc`，由调用方拥有 `std::string`，DGUI 在 private native callback 中同步扩容。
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
  resize presentation seam。它接受 Duct-owned label/color/font-size 描述，要求 opaque background，
  使用 theme 的 heading font，并要求 active frame、有效 main viewport 且所有 DGUI window scopes 已
  关闭；它不拥有 resize 状态、事件分类、
  平台选择或产品 workflow。当前正式消费者是 Linux SDL custom chrome 下的 `EditorProductUiHost`。
- `dgui_native.*`、`dgui_canvas.cpp`、`dgui_gizmo.cpp` 是唯一可以包含 `<imgui.h>` / ImGuizmo 的
  DGUI implementation seam。
  DGUI public headers 只暴露 Duct-owned types。

## 非职责

- 不拥有 backend context、RHI device、window、swapchain、font atlas 或 GPU texture lifetime。
- 不拥有 multi-viewport activation、aux close/redock、target failure 或 mixed-DPI font rebuild 产品策略；
  当前 Editor/Project Manager 继续以 backend Disabled policy 消费相同 DGUI contract。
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

engine unit tests 覆盖 DGUI frame/layout/style/draw/widget contracts；正式 Project Manager surface
与 dev-only preview scenario 共用受保护视觉基准，boundary checker 强制 production editor 不得
直接调用 native UI。

## 设计决策

DGUI 是“谁能画 native UI”的唯一答案，而不是又一套页面状态层。`DguiCanvas` 允许正式
Project Manager surface 保留经 preview oracle 批准的精确布局，同时把 draw list、popup、
text input、font atlas 和 texture conversion 锁在 DGUI 内部；这让后续替换 native substrate
不需要重写 Project Manager workflow。
