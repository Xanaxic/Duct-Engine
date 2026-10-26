---
id: imgui-backend
layer: 7
title: Native UI Backend
status: v1
path: engine/ui/imgui_backend/
group: editor-ui
cmake_targets: [duct_imgui_backend]
depends_on: [core, ui-theme, rendering-rhi, pipeline-cache, platform]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L7: Native UI Backend

## 职责

`duct_imgui_backend` 是唯一的 Dear ImGui/native UI owner。它创建和销毁 native context，
接收 platform events，注册字体/icon/纹理，维护 per-frame texture bindings，并把最终
draw data 交给 RHI renderer。editor、Project Manager、widgets、surfaces 和 tests 的产品
代码不得包含 native UI header 或调用 native API。

## Public boundary

`imgui_backend.h` 只暴露 Duct-owned descriptors、`UiTextureHandle`、font resolver、input
capture state、typed platform viewport → `WindowId` facts、受管 viewport 的 custom-chrome/hit-test/window
action、typed supplemental-presentation facts/diagnostics 以及
`HostFrameToken` / `FinalizedFrameToken`。native context、draw list、font pointer、
ImGui flags 和 RHI binding 细节都留在 `.cpp`/private helpers。实验室的一次性 failure injection
通过单独的 `imgui_backend_fault_injection_internal.h` 暴露，不是产品 API。PlatformIO/Renderer
native callbacks 由 private `imgui_viewport_callbacks_internal.*` 安装；adapter 只从当前 ImGui
context 解析唯一 callback owner 并转发。`ImGuiViewportOwner` 是唯一 viewport state owner；
Window/RHI 操作、fault policy 和 retirement state 均不进入 callback 文件或 public facade。

核心顺序是：

1. `Initialize()` 创建 context、platform input、font registry、atlas/texture registry 和 RHI
   renderer；任何一步失败都清理并返回 `Err`。
2. `BeginFrame()` 返回唯一 active token；`ProcessEvent()` 只能在初始化后调用。
3. app 通过 `Frame::Begin()` 进入 semantic UI frame；DGUI 负责窗口、控件、canvas 和
   native draw-list 转换。
4. `EndFrame()` 消费 active backend token，返回 finalized token。Disabled 路径由 `Render()` 消费；
   Required 路径由 `BuildMultiViewportFrameGraph()` 把主辅 viewport draw data 聚合进同一个
   FrameGraph、RHI frame slot 和 render lifecycle serial。
5. `Shutdown()` 在无 active frame 后先销毁 auxiliary platform windows、release targets、证明
   retirement tickets 完成，再释放 renderer/context；main Window/target 始终是 borrowed。

## 输入处理回执

`ProcessEvent` 保存键盘、文本、指针与窗口焦点的来源顺序；`ImGuiPlatformInput` 为每个事件分配
进程内序号。`BeginFrame` 只投递允许处理的批次，保存实际 native queue fence，并在 `NewFrame`
后确认该 fence 已消费，不能把“已投递”视为“已处理”。`EndFrame` 补齐原生文本 / key owner / popup
占用，通过 `ProcessedInputEvents()` 返回不含 ImGui 类型的回执；业务动作和 Pane 焦点均由产品管理。

指针按下/释放、窗口焦点与非文本快捷键形成输入边界；原生文本初始化或焦点激活未完成时继续等待，
普通连续文本不强制逐字符分帧。已消费的普通边界下一帧即可继续，不固定插入空帧。
产品请求的控件尚未绘制时可返回 `Deferred`，原批次保留序号退回队首；原生焦点激活完成后再继续。
队列尚有输入时只跳过实时坐标发布；物理悬停窗口与光标样式仍逐帧维护。捕获事件的来源窗口不等于
鼠标当前下方窗口，不能据此前者决定 Workspace 拖出或跨窗落点。`ProcessPointerEvent` 在原始事件到达时
维护按钮来源和原生捕获，不受业务批次等待限制；按下/释放处理不能与排队坐标一起延后。
Required 模式以物理悬停窗口决定本帧 hover 准入；鼠标被外部窗口遮挡时，native frame 不得
回退命中上次悬停的 viewport。此准入不依赖键盘焦点，也不清除真实坐标、active item 或释放事件。
DGUI 的 `InputState::pointerHoverAllowed` 结合当前 native host 归属，将同一帧的准入传给几何
计算的菜单、Chrome、Profiler 与视口反馈；`pointerPositionValid` 仍只表示坐标有效，不能拿它
代替悬停归属或取消已有拖拽。
`CancelInput` 统一清除来源队列、native 键盘/鼠标、active item、拖窗状态与原生捕获。
prepare / end 失败、abort、discard 和交互式缩放冻结入口执行完整取消，恢复后不重放旧 Down。
关闭、最小化或失焦按真实 WindowId 取消其来源及捕获，不清除其他窗口正在处理的输入。
`BeginFrame` 的同步 `InputEventHandler` 在前一批次完成后、native 投递前调用，携带当前 popup
占用和真实主窗口焦点。产品可将导航键标记为 `Handled`：它不进入 native IO，仍按来源顺序发布
`productConsumed` 回执，避免再生成业务动作。指针保留 native 投递以支持图像交互与作用域观察。
导航启动与按键沿相同批次等待；窗口失焦、关闭、最小化和退出的捕获释放仍由 Editor 入口即时执行。
准备批次失败时 backend 清空尚未处理的事件与 native 按键，产品清空导航状态，恢复后不重放。

## Owned components

| 组件 | 所有权 |
| --- | --- |
| `ImGuiPlatformInput` | 有序 platform event → native IO / 实际处理回执 |
| `ImGuiViewportBackend` | public lifecycle、input/IME/monitor、supplemental frame contract facade；通过 `unique_ptr` 独占唯一 viewport owner |
| `ImGuiViewportOwner` | 主窗口 borrow、aux Window/target/retirement ownership、viewport records、typed fault mailbox 和状态转换 |
| `detail::ImGuiViewportCallbackOwner` | private callback interface seam；18 个 native callback 只做 current-owner lookup 和一次转发 |
| `ImGuiFontRegistry` | asset-backed fonts，实现 `ui_theme::IFontResolver`；`FontAssetDesc` 显式声明 legacy atlas 的 glyph coverage，禁止把动态 glyph 查询误当成已上传字形 |
| `ImGuiTextureRegistry` | opaque texture handle、跨 backend rebuild 单调 generation、per-frame binding 和显式 budget |
| `ImGuiRhiRenderer` | native draw data 的 RHI translation/submission |
| `ImGuiBackend` | 上述组件的生命周期 facade |

## Multi-viewport policy

`MultiViewportPolicy::Disabled` 是默认值，也是 Project Manager 与 runtime 产品的显式策略：不安装
viewport callbacks/flags，不创建第二个 OS window。正式 Editor 的 `ProductUiHost` 显式选择
`Required`；`Required` 还由 `labs/multi_window_lab` 验证。它只允许在创建 Platform 时已
选择 `PointerRoutingPolicy::CrossWindowDrag`、且 Platform/RHI capabilities、primary Window/target identity、
backend 对应 surface intent 全部成立时初始化；任何缺项返回 `Err`，不存在 BestEffort 或 silent fallback。

Required 路径的所有 secondary viewport 都是真实 Duct owner：Platform callback 创建 deferred-visible
move-only `Window` lease，renderer callback 在同一个 `Device` 上创建 Follower
`PresentationTargetHandle`。viewport owner 只在对应 target 首次产生 `PresentedTarget` 后执行 native
`Show`；若平台已提前原生 reveal，则接受观测到的可见状态而不重复调用严格的 `Show()`，因此不会把
健康窗口误判为 first-show fault。close/redock 先 release target，再由 GPU + WSI retirement ticket 保持
Window lease，ticket 完成前禁止析构 native Window；正常路径不在 callback/destructor 中调用
device-wide wait。每帧边界只执行 `PollOnly`；若 backend 返回 shared-present-queue drain requirement，
Required product/lab owner 必须在无 active ImGui frame、无 active presentation batch 的 lifecycle safe point
显式调用 `AllowPresentQueueDrain`。该 safe point 由 Application 在 render transaction 成功返回终态
之后统一调用。`Required` 路径由 `multi_window_lab` 消费同一 supplemental contract，不从
`Tick()` 维护第二套入口；正式 Editor 与 lab 共用同一 supplemental contract，Project Manager 保持
Disabled。

owned auxiliary 使用单一 presentation 状态机：
`Hidden -> AwaitingFirstPresent -> Visible <-> Minimized -> Retiring`。只有
`AwaitingFirstPresent` 与 `Visible` 可以进入 Application request set；初始 `Hidden`、
`Minimized` 与 `Retiring` 必须排除。`Platform_ShowWindow` 只把初始 hidden viewport 推进到
`AwaitingFirstPresent`，`NotPresentedTarget` 保持该状态，首次 `PresentedTarget` 完成 native show
并推进到 `Visible`；typed minimize/restore 事件驱动 `Visible <-> Minimized`。terminal target 或
platform fault 在请求关闭 viewport 的同时推进到 `Retiring`，避免关闭窗口继续 acquire/present。

DGUI 受管辅助 host 以 `NoAutoMerge + NoDecoration` 且可接收输入的 private native marker 创建；backend 将该组合映射为
`CustomEditorChrome`，普通 undecorated viewport 仍是 `Borderless`。OS close 对受管 host 只设置 typed
close request，不立即进入 retirement；产品必须先提交 workspace return 或 pane hide，再停止绘制该 host，
随后沿正常 renderer/platform destroy 顺序释放 target 与 Window。native handle 不越过 backend。

指针预览 viewport 使用 Borderless、NoInputs 和 NoFocusOnAppearing，按实际预览矩形创建，最小
逻辑尺寸为 1×1；不受工具窗口的最小尺寸约束。它复用同一 first-present/show、supplemental
rendering 与 retirement 路径，输入穿透保证 Workspace pointer host 仍由下面的窗口决定。
NoInputs 预览窗的位置由当前 UI 帧提供；backend 不将其原生 WindowMoved 回执转为
PlatformRequestMove，避免旧位置覆盖下一帧的预览坐标。普通主窗与工具窗仍接收 OS 移动请求。
预览的 native framebuffer 开启逐像素透明，supplemental pass 每帧清为透明黑；Tab 的
Alpha blend 输出由桌面合成。透明间隙与圆角不填充工具窗口背景。

`MultiViewportBudgetDesc` 同时约束 live + retiring auxiliary Window lease 和 typed fault queue；达到
managed-window budget 后新 viewport fail closed，达到 fault budget 后 sticky fatal，两个容器都不得
无界增长。`SupplementalDiagnostics` 暴露 live Window/target、retiring lease、pending ticket、
unreleased target、queued fault 和 budget，供 lab/未来产品诊断，不暴露 vendor/native 类型。

Application 通过 UI-agnostic supplemental owner contract 返回完整 `Inactive` 或 `Submitted` frame facts。
owned auxiliary 的 platform Window operation、first-show、acquire/present/create/resize 等 target-local
失败进入有界 `SupplementalFault` 并只请求关闭该 viewport。acquire 或 present 返回
`SurfaceLost` 时，supplemental owner 将其视为 target-local terminal fact，随后经正式 target release 和
Window retirement 回收；`OutOfDate`、`Occluded`、`NotReady`、`ZeroExtent` 等仍保持瞬态。只有
identity/owner corruption、无法 exactly-once terminalize、release/cleanup 不变量破坏或 fault budget
耗尽才进入 sticky backend error；不得设置全局 quit、伪造 primary Presented 或暗中把 Required 切回
Disabled。

绝对桌面鼠标、hovered viewport、跨窗口 capture、focus、cursor、per-window DPI、monitor snapshot 和
IME 都按 typed `WindowId` 路由。`ImGuiPlatformViewportId` 仅作为 process-local opaque query key，查询只返回
primary/auxiliary、logical extent、DPI、active/focused 和 `WindowId`，不暴露 `ImGuiID` 或 native handle。
Required 路径在 `ImGui::NewFrame()` 前逐帧发布物理 hovered Duct window；只有来源队列和当前批次
都为空时才同时发布实时 desktop pointer，避免覆盖排队事件的坐标。物理悬停不能沿用 capture source 的窗口身份。且
Win32 hit-test 忽略 `NoInputs` dragged viewport，保证 restore 后和跨窗口拖拽期间 docking target 仍由鼠标
实际下方 viewport 决定。一个 ImGui context 的 mixed-DPI 字体锐度仍是未来 UI owner 的产品策略；当前
contract 保证坐标、framebuffer scale、candidate rect 和 target extent 事实真实，不冒充视觉 polish。
WindowFocus 的 source receipt 保留原窗口及 gained 状态；送往 ImGui 的应用焦点由当前 live owned
windows 在平台事件泵结束后的有序焦点边界判断，不在单个原始 loss 到达时提前取消。内部窗口
loss/gain 交接不得清空仍有效的 drag；应用真正失焦才取消全局 capture 和
排队输入。Close / Minimize 仍按所属窗口取消，不把这些事件改写成正常焦点转移。
生产路径先从 Platform 获取 position 与 hovered `WindowId` snapshot，再调用同一个 private/internal
pointer-state apply seam；该 seam 不扩大 public `ImGuiViewportBackend` API。primary 与已注册 auxiliary
window 的固定 position/`WindowId` 映射由确定性测试直接断言 `io.MousePos` 与
`MouseHoveredViewport`，另保留真实 OS/window snapshot smoke 覆盖 captured auxiliary event。

默认 UI texture budget 是固定值；超限返回显式错误，禁止隐式扩容、每帧 reset descriptor 或
固定 texture ceiling 由初始化描述显式提供；backend 不会静默扩容，也不拥有任何视觉 quality/effect tier。

字体 coverage 默认为 U+0020–U+00FF 与 U+2010–U+2027，包含 Profiler 使用的范围连接号、长破折号与省略号；
需要中文认证的 owner 必须显式选择
`FontGlyphCoverage::SimplifiedChineseCommon` 并提供真实含目标字形的字体。`multi_window_lab` 使用只含
ASCII 与固定短语 `中文输入测试` 的 OFL 子集，目的是让 M1 IME/UTF-8 gate 可观察；它不是产品中文
fallback、localization coverage 或复杂文本 shaping 的完成声明。

`UiTextureHandle` 的失效真实性只由 `ImGuiTextureRegistry` 拥有。registry 的 generation allocator
贯穿同一 registry 对象的全部 `Initialize()` / `Shutdown()` 周期，不随 DPI rebuild 重置；逻辑
unregister 立即令旧 handle 失效，slot 复用时分配新 generation。generation 空间耗尽返回
`PoolExhausted`，禁止 wrap、回到 1 或让旧 generation handle 重新解析到新资源。DGUI 只记录 opaque
handle，不能维护第二份 generation tracker。

## 非职责

- 不定义 DGUI 控件语义、主题 palette、Project Manager workflow 或 editor panel composition。
- 不让上层取得 native pointer、raw texture id 或 ImGui draw-list。
- 不提供 default font/blank icon/空纹理 silent fallback；backend-only test 如需 default atlas
  必须在测试 descriptor 中显式声明。

## 验证

backend unit tests 覆盖 token 生命周期、font/texture registry、Disabled/Required flag ordering、
main borrow、aux platform-operation/first-present/`SurfaceLost` target-local fault、failure injection、
bounded diagnostics 和 retirement error paths；GPU integration test 覆盖真实 RHI upload/update/render。隔离的
`multi_window_lab` 负责 Vulkan/D3D12 pacing、DPI/IME 与长期循环人工/真实 GPU gate。`Required` 初始化、
typed viewport mapping、managed custom-chrome bridge、close deferral 和 supplemental render-path bridge
由 backend 单测、lab 与正式 Editor Floating Tool Window 产品路径共同消费；产品 topology、detach/redock、
Chrome 与 placement 由 Editor Workspace/Window Host 文档裁决。
