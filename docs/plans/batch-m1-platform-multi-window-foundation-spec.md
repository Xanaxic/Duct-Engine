# Batch M1 — SDL3 Platform Multi-Window + ImGui Viewports 地基可执行规格

Status: M1-0 through M1-E engineering implementation and automated Windows Vulkan/D3D12
certification passed; unified visible/manual desktop matrix and user sign-off remain; X11/Wayland
are not certified (2026-07-22)

Date: 2026-07-20

Baseline branch: `main`

Baseline commit: `b2c430e0f0ae08b0d9580e42f745163ac27e0a4d`

Parent plan: `docs/plans/editor-startup-and-workspace-v2-plan.md`

Shared RHI migration: `docs/plans/batch-s1-editor-startup-loading-spec.md` S1-C 与本规格 M1-B
必须作为一次原子 public RHI v3 source migration 执行

Scope: 建立 SDL3 多原生窗口、单设备多 presentation target、Application 多窗口事件/帧事务接缝、
Dear ImGui multi-viewports platform/renderer adapter 和隔离 lab；不制作或重做 Editor 面板、布局与视觉

## 1. 执行结论

用户要的能力分成两层：

1. Dear ImGui **Docking** 负责面板在 dock tree 内拆分、合并；
2. Dear ImGui **Multi-Viewports** 负责 dock 节点拖出主窗口后创建真实 OS 窗口，并在拖回时销毁该
   OS 窗口。

当前仓库只有第一层。M1 不靠打开一个 flag 冒充第二层，而是补齐其必需的四个 owner：

| Owner | 必须拥有 | 不得拥有 |
|---|---|---|
| `duct_platform` | typed window identity、SDL window registry、窗口属性/坐标/DPI、targeted event、显示器与能力查询 | RHI surface/swapchain、ImGui viewport、Editor panel 语义 |
| `duct_rhi` | 一个 device/graphics queue 下的 N 个 presentation target、批量 acquire/submit/present、target-local failure、GPU retirement | SDL event、dock/panel、产品关闭策略 |
| `duct_application` | primary vs supplemental window 路由、一次产品帧事务、primary readiness、idle/pacing、owner shutdown 顺序 | ImGui callback、Editor panel/layout |
| `duct_imgui_backend` | `ImGuiPlatformIO` callbacks、viewport ↔ Window/target 映射、绝对坐标、IME/cursor/DPI、辅助 draw data | 直接调用 SDL/Vulkan/DXGI、全局 app quit、持久化产品布局 |

最终形态是：

```text
one Platform
  ├─ borrowed primary Window
  └─ owned auxiliary Window leases (0..N)

one RHIDevice + one graphics submission timeline
  ├─ primary PresentationTarget
  └─ auxiliary PresentationTargets (0..N)

one ImGui context
  ├─ main viewport -> borrowed Window + borrowed target
  └─ secondary viewport -> owned Window + owned target
```

M1 的产品政策固定如下：

- Windows Vulkan 与 D3D12 是首个 required 平台矩阵；
- Linux X11 只有在 capability probe 和真实测试通过后才可 opt in；
- Wayland 因缺少可靠的全局窗口位置/全局鼠标 contract，显式返回
  `MultiViewportUnavailable`，不得假装支持；
- 当前 Editor 产品继续 `Disabled`，本批次只通过 engine-only lab 证明 detach/redock；
- 未来新 Editor UI 在主 Workspace 完成 S1 `Ready` 之后显式启用，不能让辅助窗口参与首屏
  Loading readiness；
- 不保留旧/新两套 RHI frame API；S1-C 与 M1-B 一次性升到同一个 RHI v3。

## 2. 事实与决策优先级

发生冲突时按以下顺序裁决：

1. 当前仓库代码与 `CODEBASE_REALITY.md`；
2. 仓库当前锁定的 Dear ImGui 1.92.8 docking branch public header 与 backend 源码；
3. SDL3、Vulkan、DXGI 官方 contract；
4. 本规格；
5. 旧 E6/E7 路线图与 planned architecture prose。

官方参考：

- Dear ImGui Multi-Viewports：
  <https://github.com/ocornut/imgui/wiki/Multi-Viewports>
- Dear ImGui backend contract：
  <https://github.com/ocornut/imgui/blob/master/docs/BACKENDS.md>
- SDL3 window properties：
  <https://wiki.libsdl.org/SDL3/SDL_CreateWindowWithProperties>
- SDL3 targeted window events：
  <https://wiki.libsdl.org/SDL3/SDL_WindowEvent>
- SDL3 window-ID lookup：
  <https://wiki.libsdl.org/SDL3/SDL_GetWindowFromID>
- SDL3 logical/pixel window size 与 display scale：
  <https://wiki.libsdl.org/SDL3/SDL_GetWindowSize>、
  <https://wiki.libsdl.org/SDL3/SDL_GetWindowSizeInPixels>、
  <https://wiki.libsdl.org/SDL3/SDL_GetWindowDisplayScale>
- SDL3 global pointer/capture：
  <https://wiki.libsdl.org/SDL3/SDL_GetGlobalMouseState>、
  <https://wiki.libsdl.org/SDL3/SDL_CaptureMouse>
- SDL3 event wait：
  <https://wiki.libsdl.org/SDL3/SDL_WaitEventTimeout>
- Vulkan `VK_KHR_swapchain`：
  <https://docs.vulkan.org/refpages/latest/refpages/source/VK_KHR_swapchain.html>
- Vulkan per-swapchain present result、destruction-safe present fence 与 optional present wait：
  <https://docs.vulkan.org/refpages/latest/refpages/source/VkPresentInfoKHR.html>、
  <https://docs.vulkan.org/refpages/latest/refpages/source/VkSwapchainPresentFenceInfoKHR.html>、
  <https://docs.vulkan.org/refpages/latest/refpages/source/vkWaitForPresentKHR.html>
- DXGI `CreateSwapChainForHwnd`：
  <https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_2/nf-dxgi1_2-idxgifactory2-createswapchainforhwnd>
- DXGI `Present` 与 frame-latency waitable object：
  <https://learn.microsoft.com/en-us/windows/win32/api/dxgi/nf-dxgi-idxgiswapchain-present>、
  <https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_3/nf-dxgi1_3-idxgiswapchain2-getframelatencywaitableobject>

本规格把官方 ImGui SDL3/Vulkan backend 当作**行为 oracle**，不把它们并排编译进 Duct。Duct 已有自定义
Platform/RHI backend；若再引入官方 backend，会产生第二套 event/window/surface owner，并直接失去
D3D12 parity。

## 3. 当前仓库事实

| 事实 | 证据 | 架构后果 |
|---|---|---|
| Platform 只有 `CreateWindow()`，没有 typed `WindowId` 或 registry | `engine/platform/platform.h:47-72` | 事件无法稳定区分 primary/aux owner |
| `Event::windowId` 是裸 `uint32_t` | `engine/platform/event.h:136-155` | SDL identity 泄漏进 public contract，无法检测 stale generation |
| SDL window 创建无条件声明 Vulkan | `engine/platform/sdl3/platform_sdl3.cpp:137-174` | D3D12 auxiliary window 也会被错误标记 |
| 任意 `WindowClose` 都设置 Platform global quit | `engine/platform/sdl3/platform_sdl3.cpp:308-309` | 关闭一个 detached Inspector 会退出整个进程 |
| game loop 用一个全局 resize coordinator 观察全部事件 | `engine/application/game_loop.cpp:53-85` | aux resize 会重建 primary swapchain |
| event routing 把所有 `WindowClose` 当 product close | `engine/application/event_routing.cpp:9-43` | 没有 aux close 的 owner-local 语义 |
| global Input 忽略 WindowFocus，不会清 down state | `engine/platform/input.cpp:28-78` | primary 按下后焦点转 aux、在 aux 抬起会留下 stuck key/button |
| Application 只拥有一个 `Window` 和一个 `RHIDevice` | `engine/application/internal/application_internal.h:60-77` | 没有 primary identity 或 supplemental seam |
| `EngineContext` 只有一个 `window*` | `engine/application/engine_context.h:56-79` | render path 无法合法创建/识别辅助窗口 |
| RHI v2 隐含唯一 swapchain | `engine/rendering/rhi/rhi_device.h:29,217,264-268,392-404` | resize/acquire/render/present 都无法指定 target |
| color attachment 的 `Swapchain` 是隐含当前 swapchain | `engine/rendering/rhi/rhi_rendering.h:29-36` | 同一 command list 无法表达多个窗口输出 |
| Vulkan device 直接拥有一个 surface/swapchain | `engine/rendering/vulkan/vk_device.cpp:165-195,291-320,605-625` | 必须把 WSI 资源从 device singleton 拆成 target registry |
| D3D12 device 内嵌一个 HWND/swapchain/RTV heap | `engine/rendering/d3d12/d3d12_device.cpp:1196-1251,1332-1358` | 同样必须抽取 per-target 状态 |
| ImGui docking 已开、viewports 明确关闭 | `engine/ui/imgui_backend/imgui_context.cpp:34-36` | 当前只能 dock，不能产生 OS window |
| ImGui backend 只接受一个 Window 与一个主 draw data | `engine/ui/imgui_backend/imgui_backend.h:37-45,82-90` | 辅助 viewport 没有窗口、target 或 draw packet contract |
| IME state 独占 `BackendPlatformUserData` | `engine/ui/imgui_backend/imgui_platform_input.cpp:266-321` | multi-viewport backend state 没有合法存放位置 |
| architecture prose 写了 planned `MultiWindowManager::BroadcastEvent` | `docs/architecture/01-core/01-platform.md:201-216` | 不是已实现事实；广播 input 还会造成跨窗口误触发 |
| Reality 仍把 E7 Platform Multi-Window 列为后续 | `docs/architecture/CODEBASE_REALITY.md:328-330` | 不能把旧文档方向当作已有能力 |

### 3.1 当前真实调用链

```text
Platform::PollEvents
  -> one Event vector
  -> game_loop: one WindowResizeCoordinator sees every event
  -> RouteEventDecision: any WindowClose is close-like
  -> optional global Input::ApplyEvent
  -> one RHIDevice::OnFramebufferResize
  -> one RenderFrameTransaction
       -> RHIDevice::BeginFrame
       -> one implicit swapchain attachment
       -> RHIDevice::SubmitAndPresent
```

这条链只在“进程里永远只有一个产品窗口”时成立。M1 必须从真实入口改，不接受只在
`ImGuiBackend` 内私建 SDL windows/swapchains 的旁路。

## 4. 痛点中心与方案裁决

痛点中心不是 SDL 能否创建第二个窗口，而是**窗口 identity、presentation ownership 与 product
frame retirement 当前被压成了三个 singleton**。如果不先拆开，任何局部实现都会在关闭、resize、
device lost 或 UI texture retirement 时出错。

| 方案 | 结果 | 决策 |
|---|---|---|
| A. 只设置 `ImGuiConfigFlags_ViewportsEnable` | callbacks 和 renderer target 不存在；aux close 仍全局退出 | 拒绝 |
| B. 并排接入官方 `imgui_impl_sdl3` + `imgui_impl_vulkan` | 绕过 Duct Platform/RHI，重复 owner，且 D3D12 不闭合 | 拒绝 |
| C. 在 `duct_imgui_backend` 里直接创建 SDL/Vulkan/DXGI swapchain | UI 反向拥有 platform/render backend；shutdown/device-lost 无法统一 | 拒绝 |
| D. 每个 detached window 创建一个 Application/RHIDevice | world、input、GPU resource 与 frame timeline 被错误复制 | 拒绝 |
| E. 一个 Platform registry + 一个 RHIDevice 的 N targets + Duct ImGui adapter | owner、错误与 retirement 都可闭合 | **采用** |

### 4.1 不采用逐窗口独立 frame transaction

“主窗口 Begin/Submit/Present 一次，再为每个 aux 重复一次”看似容易，但会产生：

- N 份 frame-slot advance，UI/FrameGraph retirement 无法再以一个 render serial 解释；
- D3D12/Vulkan 可能每个窗口各阻塞一次 present，窗口数增加后出现 N 倍 refresh stall；
- 同一 ImGui finalized frame 被多次消费，vertex/index buffer 会在前一 command list 执行前被覆盖；
- 一部分窗口提交成功、一部分在随后调用前失败时，cleanup 语义极难证明。

M1 因此使用**一次 editor frame、一次 graphics submission、N 个 target-local present result**。M1-0
仍必须以 1/2/4 窗口实测确认 pacing；如果 backend 证据推翻该路线，必须先回写本规格再铺 public API。

### 4.2 最终 red-team 审计

| Severity | 容易埋下的雷 | 失败表现 | 本规格的硬边界 |
|---|---|---|---|
| P0 | 只在 submit 后通知 supplemental owner | all unavailable 时 target/UI 状态永远等不到 completion | Inactive/Submitted 完整 frame report 都 exactly-once |
| P0 | target 与 Window 只分别验 handle | primary target 可绑错 HWND/Window | target info 记录 WindowId，Application 交叉验证 |
| P0 | graphics fence 当作 Present 完成 | swapchain/surface/Window 被 presentation engine 继续使用时销毁 | GPU + WSI 双 completion ticket |
| P0 | 无 per-present completion 仍假装异步 | ticket 永不完成，或 redock 内隐藏全局 wait | PollOnly 返回 DrainRequired；显式 safe-point drain 或 capability unavailable |
| P0 | aux failure 直接变 frame Err | 一个 Inspector target failure 误杀主 Editor | owner-local typed fault；底层安全退役且绝不改 process quit，product 决定 UX |
| P1 | callback 立即 Show 新 aux | 首次 detach 闪黑/白空 backbuffer | hidden create；first target Presented 后才 native Show |
| P1 | runtime 才改 SDL global pointer hints | 已创建 Platform 的单窗输入政策被暗改 | CrossWindowDrag 是 creation-time policy；viewport flag 仍 Ready 后启用 |
| P1 | 把 `NoInputs` 理解成所有输入关闭 | IME/keyboard owner 被误伤 | 只建 `WindowPointerInputMode::Passthrough` |
| P1 | raw ImDrawData 主 pass 提前消费 | aux pass UAF/覆盖、texture 提前退休 | one finalized session、aggregate upload、每 viewport recorded/dropped accounting |
| P1 | all minimized 用 sleep 或第二套 wait-poll | busy-spin、丢 close/resize 或 event 乱序 | Platform bounded wait 不移出事件；PollEvents 仍是唯一 converter |

这张表是实施 review checklist，不是“已实现”声明；任何一项在代码阶段被 shortcut 绕过，M1 都不得完成。

## 5. 与 S1 Loading 的边界

Loading 与 multi-window 只共享两个基础事实：

1. editor executable 必须在任何 HWND 前声明同一进程 DPI awareness；
2. S1-C 与 M1-B 必须共享同一套 RHI v3 presentation target/batch contract。

除此之外二者完全隔离：

| Loading startup presentation | Platform multi-window |
|---|---|
| 独立 `duct_startup_presentation` | `duct_platform` + SDL3 |
| Windows 首版自持 UI thread | Application/render owner main thread |
| 不创建 RHI surface/swapchain | 每个可渲染 Window 有 presentation target |
| 不进入 `WindowId` registry | 所有 SDL product windows 都有 typed ID |
| 不属于 ImGui viewport | secondary windows 由 ImGui adapter 管理 |
| S1 Ready 后关闭 | 只允许 S1 Ready 后由未来 Editor UI opt in |

禁止把 Loading 窗口登记成 primary/aux `Window`，也禁止为了复用 M1 renderer 把 Loading 改回
SDL/RHI/ImGui。启动失败时只销毁 partial Workspace 的 primary target/window；Loading 按 S1 terminal
顺序独立关闭。

## 6. 最终依赖架构

```text
duct_editor_app (future composition only)
  -> duct_application
       -> duct_platform
       -> duct_rhi_dispatch -> Vulkan / D3D12
       -> optional render-path supplemental presentation contract
  -> duct_imgui_backend
       -> duct_platform public API
       -> duct_rhi public API
       -> Dear ImGui

duct_startup_presentation
  -> core utilities + OS backend
  -X-> duct_platform / SDL / RHI / ImGui / DGUI
```

依赖纪律：

- Platform 不引用 `rhi::Backend`；上层传 backend-neutral `WindowSurfaceIntent`；
- RHI 只借用 Platform `Window` 创建 native surface，不接收 SDL 类型；
- ImGui adapter 不 include `platform/sdl3/**`、`rendering/vulkan/**` 或
  `rendering/d3d12/**`；
- Application supplemental seam 不引用 ImGui；
- production 不依赖 `labs/**`。

## 7. Platform multi-window contract

### 7.1 Typed runtime identity

新增 `engine/platform/window_id.h`：

```cpp
namespace duct::platform {

struct WindowId {
    static constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFFU;

    std::uint32_t index = kInvalidIndex;
    std::uint32_t generation = 0;

    [[nodiscard]] bool IsValid() const noexcept {
        return index != kInvalidIndex && generation != 0;
    }
    explicit operator bool() const noexcept;
    friend auto operator==(WindowId, WindowId) noexcept -> bool = default;
};

[[nodiscard]] auto Hash(WindowId id) noexcept -> std::size_t;

} // namespace duct::platform
```

规则：

- ID 是 trivially-copyable、non-owning、process-local handle；
- registry slot 销毁后 generation 递增，stale handle 查询必须返回明确 Err；
- generation 从 1 开始；递增即将 wrap 到 0 时永久退休该 slot，禁止 ABA；
- `SDL_WindowID` 只存在于 SDL backend-private registry；
- `WindowId`、`SDL_WindowID`、`ImGuiViewportID` 都不得写入 layout/project/settings；
- `EventType::Quit` 的 `windowId` 无效；所有 window-targeted event 必须携有效 typed ID；
- 不用 `0 == main window`、`first created == primary` 等隐式约定。primary identity 由
  Application 显式保存。

### 7.2 Platform 是 registry owner，Window 是 move-only lease

`Platform::CreateWindow()` 仍返回 move-only `Window`，避免引入只转发标准容器的
`MultiWindowManager` 薄壳。内部增加 generation registry：

```text
Platform::Impl
  -> WindowRegistryState
       slot[index] = { generation, SDL_Window*, SDL_WindowID, lifecycle state }
       SDL_WindowID -> WindowId map
       retired SDL-ID tombstones / poll epoch

Window::Impl
  -> WindowId
  -> SDL_Window*
  -> shared internal lifetime token
```

不变量：

1. 成功创建后，registry entry 与 `Window` lease 同时可见；
2. move 只转移 lease，不改变 ID；
3. `Window::BeginRetirement()` 先隐藏并标记 retiring、从 live event lookup 移除；lease 析构时再销毁
   SDL window并递增 generation；
4. 已 retiring/stale ID 的操作显式失败；
5. public Platform owner 仍必须晚于所有 Window lease 销毁；内部 lifetime token 只防止 teardown
   顺序错误演变为 UAF，不把隐藏 shared ownership 当正常产品生命周期；
6. 所有 SDL video/window API 保持 main-thread-only，并在 debug/test build 检查 owner thread；
7. `Platform::PollEvents()` 是唯一 SDL event pump owner。

SDL 可能复用 `SDL_WindowID`。converter 必须结合 registry creation timestamp/poll epoch 拒绝创建前的
旧事件；销毁 ID 至少保留到下一次成功 Poll 后再移出 tombstone。对已销毁窗口迟到的 move/resize/focus
event 做 bounded diagnostic 后丢弃，不把正常 retirement 变成 global failure；对 live entry 的转换错误仍
返回 Err。

### 7.3 WindowDesc 与 Window 操作

S1 的 visibility/surface-intent 变更与 M1 一次实现，最终 public contract 至少表达：

```cpp
enum class WindowInitialVisibility : std::uint8_t { Visible, Deferred };
enum class WindowShowActivation : std::uint8_t { NoActivate, Activate };
enum class WindowSurfaceIntent : std::uint8_t { NativeHandleOnly, VulkanSurface };
enum class WindowTaskbarMode : std::uint8_t { Normal, Utility };
enum class WindowDecoration : std::uint8_t { Native, Borderless };
enum class WindowPointerInputMode : std::uint8_t { Normal, Passthrough };
enum class PointerRoutingPolicy : std::uint8_t {
    SingleWindowDefault,
    CrossWindowDrag,
};

struct WindowLogicalPosition {
    std::int32_t x = 0; // virtual-desktop logical coordinates; negative is valid
    std::int32_t y = 0;
};

struct WindowDesc {
    // existing title/size/vsync/highDpi...
    WindowInitialVisibility initialVisibility = WindowInitialVisibility::Visible;
    WindowSurfaceIntent surfaceIntent = WindowSurfaceIntent::VulkanSurface;
    WindowTaskbarMode taskbarMode = WindowTaskbarMode::Normal;
    WindowDecoration decoration = WindowDecoration::Native;
    WindowPointerInputMode pointerInputMode = WindowPointerInputMode::Normal;
    std::optional<WindowId> parent;
    std::optional<WindowLogicalPosition> initialPosition;
    bool focusable = true;
    bool alwaysOnTop = false;
};

struct PlatformInitDesc {
    // existing fields...
    PointerRoutingPolicy pointerRouting =
        PointerRoutingPolicy::SingleWindowDefault;
};
```

精确命名可在实现时按现有 chrome 类型消重，但不能丢掉上述语义。不要再加一个
`isImGuiViewport` bool；Platform 不认识 ImGui。

`Window` 至少提供：

- `Id() -> WindowId`；
- logical client size 与 framebuffer size；
- virtual-desktop logical `GetPosition/SetPosition`；
- `Show(WindowShowActivation)`、`Hide()`、`Activate()`；
- `SetParent(std::optional<WindowId>)`；
- `BeginRetirement() -> Result<void>`：隐藏并使窗口不再接收/产生产品 event，但保留 native resource
  直到 lease 析构；只用于需要等待外部 surface retirement 的 owner；
- `IsVisible/IsFocused/IsMinimized`；
- `SetTitle`、`SetOpacity`、`SetAlwaysOnTop`、`SetPointerInputMode`；
- `GetDisplayScale`；
- 现有 native-handle、text-input、IME、cursor 与 chrome 操作。

`Platform` 还提供：

- `GetGlobalPointerPosition()`；
- `GetPointerFocusWindowId()`；
- `SetPointerCapture(std::optional<WindowId>)`；
- `WaitForEvents(std::chrono::milliseconds timeout) -> Result<PlatformEventWaitOutcome>`，outcome 为
  `EventAvailable | TimedOut`；
- 上述 API 只在 capability 为 true 时可用，错误显式返回。

`SetPointerCapture(Some(id))` 中的 ID 是 ownership/foreground guard，不是假装 SDL 能按任意 ID 选择
capture target：backend 必须验证 ID live 且当前是 foreground pointer/focus window，之后才短时调用
process-global capture；不匹配返回 Err。capture 只覆盖真实 button-down/drag 区间，mouse-up、focus loss、
fault 与 shutdown 必须释放。SDL 官方明确提示 global capture 可能影响其他窗口/应用，禁止把它常驻整个
Editor lifetime。

`WaitForEvents` 只允许 Platform owner/main thread 在无 event-poll reentrancy 时调用。SDL backend 使用
不移出队列的 wait 形式唤醒，下一轮仍由唯一 `PollEvents()` 取得、转换和排序事件；不得让 wait path
私下消费一条 close/resize 后丢失。pending retirement、fallback frame limiter、occlusion probe 或其他
deadline 存在时取最早 deadline 作为 bounded timeout，禁止无条件无限等待。

所有 fallible 操作返回 `Result<T>`。getter 失败不得用 `(0,0)`、`1.0f` 或 `false` 静默冒充
真实值。重复 Show/Hide 是否允许必须按状态机明确；S1 的 deferred first-show 仍采用严格
`Deferred -> Visible` transition。

`BeginRetirement()` 是不可回滚 transition：先在内存中 quarantine ID/event routing，再请求 OS hide。
hide 失败作为 Error 上报，但窗口仍保持 Retiring 并由 lease/ticket 路径最终销毁；不得因 hide Err 把已经
release target 的窗口重新变回 Live。

parent 是 non-owning typed relation：parent 必须属于同一 Platform 且 live；self-parent、cycle、stale parent
明确 Err。改变 parent 不转移 Window lease/target ownership。parent 开始 retirement 前，所有 child 必须已
reparent 或进入 retirement；shutdown trace 先 aux 后 primary 正是这条不变量的产品实现。

### 7.4 Display、坐标与能力

新增 data-only snapshot：

```cpp
struct DisplaySnapshot {
    DisplayId id;
    DesktopLogicalRect bounds;
    DesktopLogicalRect usableBounds;
    float dpiScale = 1.0F;
    bool primary = false;
};

struct MultiWindowCapabilities {
    bool topLevelWindows = false;
    bool absoluteWindowPosition = false;
    bool globalMousePosition = false;
    bool hoveredWindowIdentity = false;
    bool crossWindowPointerCapture = false;
    bool pointerInputPassthrough = false;
    bool perWindowDpi = false;
    bool utilityWindows = false;
    bool parentWindows = false;
};
```

`Platform::GetDisplays()` 返回本次查询的 owned snapshot；显示器 hotplug 后下一帧更新。ImGui
`ImGuiPlatformMonitor` 只能从该 snapshot 构建，不缓存 SDL 指针。

坐标规则：

- Window position/size 与 ImGui viewport `Pos/Size` 使用虚拟桌面 logical coordinates；
- framebuffer extent 只用于 RHI；
- pointer event 同时保留 window-local logical position，以及 capability 可用时的 desktop logical
  position和 validity；现有 Input 使用 local，multi-viewport ImGui 使用 desktop；
- negative desktop coordinates 合法；
- DPI/display change 必须 target 到具体 `WindowId`；
- `BackendFlags_HasMouseHoveredViewport` 只有在平台能准确给出 hovered window 时才设置。

Windows required capability 必须全真。Required multi-viewports 还要求 Platform 创建时选择
`CrossWindowDrag`；SDL auto-capture/click-through 等全局 hint 只能由 Platform backend 按该 policy
设置并在 lifecycle 中恢复/记录，ImGui adapter 不直接改 SDL global state。X11 在 probe 后才可宣称；Wayland 对
`absoluteWindowPosition/globalMousePosition` 返回 false，因此 Required policy 初始化失败，不进行
“窗口都堆在 (0,0)”式降级。

### 7.5 Event contract 与 close policy

`Event::windowId` 从裸整数一次性迁移为 `WindowId`，并补当前缺失的 targeted lifecycle facts：

- `WindowMoved` + virtual-desktop logical position；
- `WindowPointerEnter` / `WindowPointerLeave`；
- 现有 resize/framebuffer-resize/focus/display-scale/close 全部继续 target 到 WindowId；
- 若 SDL backend 需要 minimized/restored/visibility event 才能及时更新 request eligibility，则新增
  对应 typed event，不用每帧猜 SDL flags。

窗口事件路由表固定为：

| Event | target | Platform 行为 | Application/owner 行为 |
|---|---|---|---|
| SDL process quit | none | `ShouldQuit = true` + `Quit` event | 进入产品关闭流程 |
| primary close | primary ID | 只产生 event，不设 Platform global quit | `OnCloseRequested` / dirty-state workflow |
| auxiliary close | aux ID | 只产生 event，不设 Platform global quit | ImGui adapter 设置 `PlatformRequestClose` |
| primary framebuffer resize | primary ID | typed event | primary resize coordinator + primary target |
| auxiliary framebuffer resize | aux ID | typed event | aux target pending resize |
| primary input | primary ID | typed event | UI 先消费，未消费才给 global Input |
| auxiliary input | aux ID | typed event | 只给 owning supplemental host；默认不进 global Input |
| unknown/stale window | stale/unknown | bounded diagnostic + discard | 不退出、不 resize、不广播 |

删除 planned doc 中的 `BroadcastEvent(event)` 方向。跨窗口快捷键若未来需要，必须由 product command
owner 基于 focused window、capture state 与明确 command scope 决定，不能由 Platform 广播原始键鼠。

`Platform::ShouldQuit()` 只代表真正的 process-level quit。主窗口关闭仍由 Application 的
close-veto/dirty-state contract 决定，辅助窗口关闭永不修改它。

多窗口会放大 SDL resize/move/mouse-motion burst。M1-A 必须给当前固定容量 EventQueue 增加明确政策：

- 同一 Poll epoch 内，只对同一 WindowId 的冗余 move、logical/framebuffer resize、display-scale 和
  pointer-motion 做有界 coalescing；
- resize 保留最后 extent，pointer-motion 保留最后 absolute position并累加可证明的 relative delta；
- interactive-resize begin/end、close、focus、key、button、wheel、text、IME 绝不跨序合并；
- coalescing 后仍超过配置 budget 时返回带 event type/window/count 的显式 Error；
- 1/2/4 window resize storm 有 deterministic test，正常拖拽不因旧 256 常量随机失败；
- 不用无界 vector 把 event flood 变成内存增长。

### 7.6 ImGui viewport flags 到 Platform 的映射

adapter 只能通过 public Window contract 表达：

| ImGui viewport flag/事实 | Window policy |
|---|---|
| 新 secondary viewport | Deferred/hidden create，定位和尺寸完成后 Show |
| `NoDecoration` | Borderless |
| `NoTaskBarIcon` | Utility |
| `TopMost` | AlwaysOnTop |
| `NoFocusOnAppearing` | Show(NoActivate) |
| `NoInputs` | Pointer Passthrough；只改变 mouse hit-test，不暗中停止 keyboard/text-input；capability 不支持时 Required policy fail closed |
| parent viewport | typed parent WindowId |

SDL property/flag 的具体选择留在 SDL backend。adapter 不出现
`SDL_PROP_WINDOW_CREATE_*`、`HWND` 或 `SDL_Window*`。

这里的 Show 不是在 ImGui void callback 内立刻暴露空 backbuffer：callback 只 latch `showRequested` 与
activation intent；新 target 即使 native Window 尚 hidden，也作为 `AwaitingFirstPresent` 请求进入下一批。
只有该 target 返回首次 `PresentedTarget` 后，safe boundary 才调用真实 `Window::Show`。NotPresented 保持
hidden，create/present failure 直接走 hidden retirement。Windows Vulkan/D3D12 必须由 S1-0/M1-0 共同证明
hidden Present -> Show 的 surface/extent stability；证明失败则 Required multi-viewports unavailable，不能接受
detach 时黑/白窗闪烁。

## 8. RHI v3：一个 device，N 个 presentation targets

### 8.1 Public target identity 与 factory

`engine/rendering/rhi/rhi_handles.h` 增加 generation-checked
`PresentationTargetHandle`。新增 `rhi_presentation.h`：

```cpp
enum class PresentationPacingRole : std::uint8_t {
    PrimaryFramePacer,
    Follower,
};

struct PresentationTargetDesc {
    PresentMode preferredPresentMode = PresentMode::Fifo;
    PresentationPacingRole pacingRole = PresentationPacingRole::Follower;
    bool transferSource = false;
    std::string debugName;
};

struct PresentationTargetInfo {
    platform::WindowId windowId{};
    Format colorFormat = Format::Undefined;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    PresentMode actualPresentMode = PresentMode::Fifo;
    PresentationPacingRole pacingRole = PresentationPacingRole::Follower;
};

struct RHIDeviceCreateResult {
    std::unique_ptr<RHIDevice> device;
    PresentationTargetHandle primaryPresentationTarget;
};
```

factory 仍可借 primary Window 完成 Vulkan surface/queue-family 选择，但返回值必须显式携带 primary target；
不得让 device 内部保留“特殊的、无法命名的主 swapchain”。创建 additional target：

```cpp
auto RHIDevice::CreatePresentationTarget(
    const platform::Window& window,
    const PresentationTargetDesc& desc)
    -> Result<PresentationTargetHandle>;

auto RHIDevice::GetPresentationTargetInfo(PresentationTargetHandle target) const
    -> Result<PresentationTargetInfo>;

auto RHIDevice::NotifyPresentationTargetExtentChanged(
    PresentationTargetHandle target,
    std::uint32_t width,
    std::uint32_t height) -> Result<void>;
```

规则：

- 一个 `RHIDevice` 只有一个 adapter/logical device/direct graphics queue ownership；
- 一个 native Window 对应零或一个 live presentation target；
- target registry 必须记录创建时的 typed `WindowId`；同一 live `WindowId` 再次创建 target 是明确 Err，
  `PresentationTargetInfo::windowId` 让 Application 能验证 target/window 绑定，而不是只验证两个句柄各自有效；
- target 创建时重新验证 selected adapter/queue 对该 surface 的 present capability；
- 无法支持第二个 surface 时返回 target-local Err，不创建第二个 device，不切换 primary adapter；
- `PresentationTargetInfo` 返回该 target 的真实 format/extent/mode，不从 primary 复制；
- primary factory 必须从 `RHIConfig` 显式构造 primary target desc：present mode 沿用产品配置，
  `pacingRole = PrimaryFramePacer`；不得因为 `PresentationTargetDesc` 的普通默认值是 `Follower` 而依赖
  factory 内部的隐藏特例；
- M1 device lifetime 中恰有一个 named primary target；additional-target API 只接受 `Follower`，第二个
  `PrimaryFramePacer` 明确 Err。primary 只能在所有 followers 已 release、无 active batch 的 shutdown
  顺序中 release；这是一条可验证 role invariant，不是无法命名的 implicit swapchain；
- device 创建时一次探测并启用选定的 WSI present-completion 能力，把实际 retirement mode 记录在
  RHI capabilities/diagnostic 中；不能等第一次 redock 才发现需要一个创建 device 时未启用的 extension；
- `GetSwapchain()`、无 target 的 `OnFramebufferResize()` 与 implicit factory 一次删除，不留 shim。

### 8.2 Begin batch contract

每个产品帧先收集 primary 与当帧 eligible auxiliary targets，再一次 begin：

```cpp
struct PresentationTargetRequest {
    PresentationTargetHandle target;
};

enum class PresentationUnavailableReason : std::uint8_t {
    ZeroExtent,
    NotReady,
    OutOfDate,
    Occluded,
    SurfaceLost,
};

struct AcquiredPresentationTarget {
    PresentationTargetHandle target;
    PresentationTargetInfo info; // exact image extent/format for this acquisition
};

struct UnavailablePresentationTarget {
    PresentationTargetHandle target;
    PresentationUnavailableReason reason;
};

struct FailedPresentationTargetAcquire {
    PresentationTargetHandle target;
    Error failure;
};

class PresentationBatch; // move-only, exactly-once terminalized

struct PresentationBatchActive {
    PresentationBatch batch;
    FrameResourceContext frame;
    std::vector<AcquiredPresentationTarget> acquired;
    std::vector<UnavailablePresentationTarget> unavailable;
    std::vector<FailedPresentationTargetAcquire> failed;
};

struct PresentationBatchInactive {
    std::vector<UnavailablePresentationTarget> unavailable;
    std::vector<FailedPresentationTargetAcquire> failed;
};

using BeginPresentationBatchOutcome =
    std::variant<PresentationBatchActive, PresentationBatchInactive>;

auto RHIDevice::BeginPresentationBatch(
    std::span<const PresentationTargetRequest> requests)
    -> Result<BeginPresentationBatchOutcome>;
```

硬语义：

1. request 为空、重复 target、stale handle，或 normal-running request 缺少 registered primary target，
   都是 caller error；
2. 至少一个 target acquired 才返回 `PresentationBatchActive` 并推进一个 device frame slot；
3. primary unavailable、aux acquired 仍是 Active，允许主窗口最小化时继续渲染 detached tools；
4. 全部 unavailable 返回 Inactive，RHI 不存在 active frame，上层不得 Abort；
5. 单个 target 的非 device-lost acquire failure 进入 `failed`，不抹掉已 acquired sibling；owner 在
   保证本批 cleanup/submit 后处理它；
6. outer Err 只表示 batch 未建立且不能按 target-local 事实继续，例如 request 预验证失败或
   batch-global device lost；
7. Active batch 必须由 `AbortPresentationBatch(std::move(batch))` 或
   `SubmitAndPresent(std::move(batch), cmd)` 恰好终结一次；
8. batch token、acquired image index、native semaphore/fence 不泄漏给上层；
9. 在任何 native acquire 前完成 handle/duplicate/state 预验证；expected partial acquire 保留成功
   targets，其他进入 unavailable/failed。Vulkan 没有通用 image-unacquire，禁止设计一个实际无法实现的
   “后续 target 失败就回滚前面 acquire”contract；partial acquire 后的 global device lost 直接进入
   device-lost terminal。

Application eligibility 不能用 `Window::IsVisible()` 一刀切：primary pre-ready 与 aux
`AwaitingFirstPresent` 都是 hidden-but-required presentation targets，必须进入 request set。普通 hidden/
minimized follower 才按 pacing policy 排除。

acquire wait policy 按 pacing role 冻结：primary 可以使用当前产品允许的 blocking/bounded acquire 作为
frame pacer；followers 必须使用 M1-0 证明的 non-blocking/有界 acquire。Vulkan `VK_NOT_READY`/
`VK_TIMEOUT` 映射为 target-local `NotReady`，不当 Err，也不让第 N 个 follower 串行阻塞整个 batch。

现有 frame resource ring 必须从“唯一 swapchain image count”解耦为 device-global frame slots。每个
target 独立维护 image ownership/in-flight tracking；target image count 与 device frame-slot count 不相等
也是合法状态，backend 必须按 image fence/semaphore 证明复用安全。

### 8.3 Explicit presentation attachment

`RenderingAttachmentTargetKind::Swapchain` 改为
`RenderingAttachmentTargetKind::PresentationTarget`，并携
`PresentationTargetHandle`：

```cpp
struct RenderingAttachmentTarget {
    RenderingAttachmentTargetKind kind =
        RenderingAttachmentTargetKind::PresentationTarget;
    PresentationTargetHandle presentationTarget{};
    TextureHandle texture{};
};
```

规则：

- attachment target 必须属于当前 Active batch 的 acquired set；
- unavailable、retiring 或未请求 target 用于 recording 时返回 validation Err；
- color format 与 render extent 来自该次 `AcquiredPresentationTarget::info`；
- main FrameGraph 和 auxiliary UI pass 可以在同一 command list 中引用不同 target；
- depth attachment 仍不得指向 presentation target；
- copy/readback 是否允许由 target desc/capability 决定，不靠主 swapchain 假设。

这是一轮全仓 source migration：所有 FrameGraph、clear/integration test、mock RHI 与 backend command
list 一次性显式传 primary target。不得保留 `Swapchain` 枚举作为“默认主 target”兼容别名。

FrameGraph 同步迁移：

- `ImportBackbuffer("swapchain", ...)` 改为
  `ImportPresentationTarget(name, target, acquiredInfo, frameResource)`；
- 同一 graph 可导入多个不同 target，同一 target 重复导入必须拒绝；
- imported ownership/output kind 从 implicit `Swapchain` 改为 explicit `PresentationTarget`；
- 每个 imported target 的 initial/final state、format、extent 独立验证，最终必须回到 Present；
- graph 未 acquire 的 target 不得 import；
- Editor/Project Manager render path 初始化从 explicit primary target info 获取 format/extent，不再调用
  `GetSwapchain()`；
- physicalization、alias/barrier logic 不把 presentation target 当普通可别名 Texture。

### 8.4 Submit/present outcome

```cpp
struct PresentedTarget {
    PresentationTargetHandle target;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bool suboptimal = false;
};

enum class NotPresentedReason : std::uint8_t {
    OutOfDate,
    Occluded,
    SurfaceLost,
    StillDrawing,
};

struct NotPresentedTarget {
    PresentationTargetHandle target;
    NotPresentedReason reason;
};

struct FailedPresentationTarget {
    PresentationTargetHandle target;
    Error failure;
};

using PresentationTargetSubmitOutcome =
    std::variant<PresentedTarget, NotPresentedTarget, FailedPresentationTarget>;

class SubmittedPresentationBatch {
  public:
    [[nodiscard]] auto Progress() const noexcept -> GpuProgressValue;
    [[nodiscard]] auto TargetOutcomes() const noexcept
        -> std::span<const PresentationTargetSubmitOutcome>;
};

using SubmitPresentationBatchOutcome =
    std::variant<SubmittedPresentationBatch, RhiUntrackableSubmission>;
```

`SubmitAndPresent` 的 outer Err 继续只表示 GPU submission 肯定没有发生。成功提交后：

- 一个 `GpuProgressValue` 覆盖该 command list 里所有 primary/aux GPU work；
- 每个 acquired target 必须恰好出现一个 target outcome；
- 一个 aux target out-of-date/occluded/failure 不篡改 primary 的 Presented 事实；
- target-local `FailedPresentationTarget` 由上层按 owner 决定关闭 aux、重建或让 primary startup fail；
- device-lost/untrackable 保持 batch-global terminal；
- `PresentedTarget` 原子携带本次 present 使用的非零 extent，S1 只读取 primary 的这项；
- 未来新增 reason 必须触发 exhaustive mapping 更新，不能进入 default success。

`RhiUntrackableSubmission` 不是可重试的 target-local 结果。它表示 native submit 可能已发生但无法取得
可用于安全退休的 common progress：device 立即进入 poisoned/terminal 状态，拒绝后续 batch；当前 UI
recording session 走 failure discard，所有 target/window 只允许经显式 device-loss/global-drain teardown
收口。不得伪造 per-target outcomes，也不得回到正常 `ReleasePresentationTarget()` 队列继续运行。

### 8.5 Backend mapping

#### Vulkan

Vulkan backend 拆为：

```text
VulkanDevice
  -> instance / physical device / logical device / queues / global frame ring
  -> PresentationTargetRegistry
       target -> VkSurfaceKHR + VulkanSwapchain + per-image/per-frame sync
```

实施要求：

- primary surface 可先创建用于 adapter/queue selection，随后登记成普通 target；
- additional surface 创建后验证选定 present queue family；
- acquire 逐 target 执行；follower 使用冻结的 non-blocking/有界 timeout，`VK_NOT_READY/VK_TIMEOUT`、
  out-of-date/surface-lost 分别进入 typed unavailable；
- 一个 queue submit 等待本批次全部 acquired-image semaphores，signal batch render completion；
- `vkQueuePresentKHR` 用一个 `VkPresentInfoKHR` 表达多个 swapchains，并读取每个
  `pResults[i]`；
- overall/per-target `VK_SUCCESS`、`VK_SUBOPTIMAL_KHR`、
  `VK_ERROR_OUT_OF_DATE_KHR` 与 surface/device-lost 精确分类；
- resize/recreate 只影响对应 target；
- surface 必须晚于其 swapchain 销毁、早于 native Window 销毁。

#### D3D12

D3D12 backend 拆为：

```text
D3D12Device
  -> ID3D12Device / one direct queue / allocator+command-list frame ring / one fence timeline
  -> PresentationTargetRegistry
       target -> HWND + IDXGISwapChain3 + RTVs + back-buffer index/state
```

实施要求：

- 每个 HWND 最多一个 flip-model swapchain；
- 所有 target 的 barriers/draws 录入一次 command list，ExecuteCommandLists + Signal 只做一次；
- Present 按冻结顺序执行，结果逐 target 记录；后一个 Present 失败不得抹掉前一个成功事实；
- 只有 `S_OK` 是 Presented；`DXGI_STATUS_OCCLUDED`、still-drawing 与未知 success status
  分开分类；
- refresh back-buffer index 只在对应 native status 允许时执行；
- ResizeBuffers、RTV rebuild 与 back-buffer state 只属于对应 target；
- device removed/reset 是 batch-global，普通 target occlusion 不是 device lost。

### 8.6 Presentation pacing

不能让四个 60 Hz 窗口变成约 15 Hz editor loop。策略由 `PresentationPacingRole` 固定：

- 一个 Application presentation set 恰好登记一个 `PrimaryFramePacer`；缺失或重复是 invalid
  composition；
- 每批 request 始终包含 primary，即使它最终返回 minimized/occluded unavailable；Active acquired set
  可以没有 primary；minimized primary 由 target-specific extent path 标为 zero-extent unavailable，
  不要求 RHI 理解产品窗口角色；
- primary 成功 Present 时使用产品配置的 vsync/present mode 作为正常 frame pacer；
- primary unavailable 但 follower 可 Present 时，Application 使用 M1-0 冻结的显式 fallback frame limiter；
  不 busy-spin，也不把某个 aux 悄悄提升成持久 primary；
- follower 优先使用不会额外串行阻塞 frame loop 的受支持模式；
- follower acquire 的 timeout policy 同样不能引入 N 倍等待；NotReady 只跳过该 target，本批其他 target
  继续；
- actual mode 必须可查询并记录，不能静默从 Mailbox/Immediate 退到四份 FIFO 后仍声称无额外成本；
- occluded/minimized follower 从请求集暂时排除，并由 event wait/低频 probe 唤醒；primary 保留在请求中
  以维持明确 outcome 与 pacing 状态；
- 不用 arbitrary sleep 模拟 pacing。

M1-0 在 Vulkan/D3D12 各测 1/2/4 visible windows：

- CPU frame time、GPU submission count、Present call duration；
- primary/follower actual mode；
- minimized/occluded follower；
- 两块不同 DPI/refresh monitor；
- 连续 detach/redock 100 次。

准入门：窗口数增加不能造成近似 N 倍 refresh-interval 阻塞；每 editor frame 的 graphics submission
保持 1。若 driver/platform 无法满足，先设计显式 follower throttling contract 并重审，不允许藏在 backend。

### 8.7 Target retirement 与 Window lifetime

直接在 aux close 时 `WaitIdle` 会卡住整个 Editor，直接销毁 Window 又违反 surface/swapchain lifetime。
新增非阻塞 retirement：

```cpp
struct PresentationTargetRetirementTicket {
    std::uint64_t serial = 0;
};

enum class PresentationRetirementServiceMode : std::uint8_t {
    PollOnly,
    AllowPresentQueueDrain,
};

struct PresentationRetirementServiceResult {
    std::uint32_t retiredTicketCount = 0;
    bool presentQueueDrainRequired = false;
};

auto RHIDevice::ReleasePresentationTarget(PresentationTargetHandle target)
    -> Result<PresentationTargetRetirementTicket>;

auto RHIDevice::ServicePresentationTargetRetirements(
    PresentationRetirementServiceMode mode)
    -> Result<PresentationRetirementServiceResult>;

auto RHIDevice::IsPresentationTargetRetired(
    PresentationTargetRetirementTicket ticket) const -> Result<bool>;
```

release 语义：

1. handle 立即从 live registry 失效，不再进入新 batch；
2. RHI 记录该 target 最后一次 batch 的 common GPU progress，以及最后一次 native Present 的 WSI
   completion identity；
3. ticket 只有在 **GPU work 与 presentation engine 两者**都不再使用该 target 后才完成；graphics
   fence 单独退休不构成 swapchain destruction 证据；
4. 双重 completion 后，按 render views/framebuffers -> swapchain -> surface 顺序销毁；
5. ImGui adapter 把已隐藏的 owning `Window` lease 放入有界 retirement queue；
6. ticket 完成后才析构 Window；
7. 从未提交/Present 的 target 可同步完成；
8. device-lost/shutdown 有显式 terminal drain 路径，不能留下永远不完成的 fence；
9. 正常 runtime close 禁止 per-window `DeviceWaitIdle`；只允许最终 device shutdown 或已有全局 drain
   证据下使用全局等待。

`ReleasePresentationTarget` 与 `IsPresentationTargetRetired` 永不偷偷阻塞。Application 每个 safe frame
boundary 先调用 `PollOnly`；有 per-present completion 时它只轮询并推进 tickets。若 device-frozen
retirement mode 只能依赖 shared present-queue drain，`PollOnly` 必须返回
`presentQueueDrainRequired = true`，不能假装 ticket 会自然完成。只有 product/lab 明确进入无 active batch 的
safe point，才可调用 `AllowPresentQueueDrain`；这个调用可能阻塞，必须有 timing diagnostic，不能藏在
Window destructor、redock callback 或 `Is...Retired()` getter 中。

retirement queue 有显式 budget 与 diagnostic。达到 budget 时暂停创建新 aux viewport并返回 sticky
failure；不得泄漏窗口，也不得静默改成 blocking wait。

backend completion proof：

- Vulkan 优先使用经 capability 检查的 per-present completion primitive（例如 present fence 或
  present-id/wait 路径）；具体 extension 以当前 SDK/driver probe 为准，不能只看 header 存在；
- 若 Vulkan 目标机器没有 per-present completion，M1-0 必须测量并冻结显式 present-queue drain policy；
  不得把 `vkDeviceWaitIdle` 或每次 redock 的未知全局 stall 藏进 `ReleasePresentationTarget`；
- 如果 shared present-queue drain 的 worst-case/交互 hitch 在 M1-0 无法形成可接受的有界政策，则该设备
  对 `MultiViewportPolicy::Required` 返回 unavailable；不能让 retirement queue 永久增长；
- D3D12 必须用 DXGI/direct-queue 可证明的 back-buffer/present release 条件；仅有 command-queue fence
  但仍有 compositor-owned present work 时同样不能提前完成 ticket；
- M1-0 证据必须分别记录 GPU-complete 与 WSI-complete 时间，不把两者压成一个 bool。
- 选定策略必须在 device creation 时冻结并进入 capability/diagnostic；若使用 Vulkan present-id/wait 或
  present-fence 路线，对应 extension/feature 必须在逻辑设备创建前完成 probe 和 enable。

### 8.8 Target state machine

```text
Creating
  -> Live
  -> ResizePending -> Live
  -> AcquiredInBatch -> Submitted -> Live
  -> Retiring -> Retired

Creating -> Failed
Live/ResizePending -> SurfaceLost -> Recreate or Retiring
any live state -> DeviceLost (batch-global terminal)
```

禁止状态：

- Window 已销毁但 target/surface 仍 live；
- target 已 release 仍出现在 request/attachment；
- 同一 target 同时属于两个 active batches；
- zero extent 创建/recreate swapchain；
- aux target failure 自动标记 primary not-present；
- primary-only helper 绕开 batch contract。

## 9. Application 与产品帧事务

### 9.1 EngineContext 与 Application ownership

`EngineContext` 增加：

```cpp
platform::Platform* platform = nullptr;
platform::Window* window = nullptr; // 明确定义为 borrowed primary，保留现有消费者语义
platform::WindowId primaryWindowId{};
rhi::RHIDevice* rhiDevice = nullptr;
rhi::PresentationTargetHandle primaryPresentationTarget{};
```

Validation 固定：

- rendering context 必须同时有 device、有效 primary target 与 primary Window；
- `primaryWindowId == window->Id()`；
- target info 查询必须成功；
- primary target info 的 `windowId == primaryWindowId`；不能只证明 Window 和 target 分别有效；
- Platform pointer 在可创建 supplemental windows 的 contract 中必需；
- 不把 aux Window vector 放进 Application；它属于明确注册的 supplemental owner。

Application 析构顺序必须显式，而不是依赖成员声明偶然正确：

```text
stop event/frame production
  -> supplemental host DestroyPlatformWindows
  -> release aux targets + drain retirement tickets/windows
  -> shutdown UI/render path
  -> release primary target + final WSI/GPU drain while primary Window lives
  -> verify no live target/ticket / destroy RHIDevice
  -> destroy primary Window
  -> destroy Platform
```

最终 shutdown 允许一次显式全局 device/queue drain，但必须发生在所有 product frame 停止后，并把
错误纳入 shutdown Result/diagnostic；不能靠 `RHIDevice` destructor 遇到 live targets 时静默清理。

### 9.2 Optional supplemental-window render contract

在 Application 层新增不引用 ImGui 的窄接口，并由 `RenderPathRuntimeContract` 在 create 时捕获
borrow；不使用 global callback registry，也不在运行时 dynamic registration 任意 owner：

```cpp
struct SupplementalPresentationInactiveResult {
    std::vector<rhi::UnavailablePresentationTarget> unavailable;
    std::vector<rhi::FailedPresentationTargetAcquire> failedAcquires;
};

struct SupplementalPresentationSubmittedResult {
    rhi::GpuProgressValue progress;
    std::vector<rhi::UnavailablePresentationTarget> unavailable;
    std::vector<rhi::FailedPresentationTargetAcquire> failedAcquires;
    std::vector<rhi::PresentationTargetSubmitOutcome> outcomes;
};

using SupplementalPresentationFrameResult =
    std::variant<SupplementalPresentationInactiveResult,
                 SupplementalPresentationSubmittedResult>;

class ISupplementalPresentationPath {
  public:
    virtual ~ISupplementalPresentationPath() = default;

    [[nodiscard]] virtual bool OwnsSupplementalWindow(
        platform::WindowId window) const noexcept = 0;

    [[nodiscard]] virtual auto CollectPresentationTargets(
        EngineContext& engine)
        -> Result<std::vector<rhi::PresentationTargetHandle>> = 0;

    [[nodiscard]] virtual auto OnSupplementalPresentationFrameResult(
        EngineContext& engine,
        const SupplementalPresentationFrameResult& result)
        -> Result<void> = 0;
};
```

`SupplementalPresentationFrameResult` 是 Application-owned、call-scoped 的强类型 variant：

```text
Inactive
  -> unavailable targets
  -> failed acquires

Submitted
  -> common GPU progress
  -> unavailable targets
  -> failed acquires
  -> per-acquired-target submit outcomes
```

Application 只把该 supplemental owner 本帧收集到的 targets 过滤进 owned report；callback 参数引用不得
逃逸调用。
即使所有 targets 都 unavailable、没有 active RHI frame，也必须发送一次 `Inactive` report；否则 adapter
无法推进 target-local recreate/probe 状态。`RhiUntrackableSubmission` 不构造普通 report，而走 frame failure
与 device terminal teardown。

report 中的 `FailedPresentationTargetAcquire/FailedPresentationTarget` 是 owner-local **data fact**，不等于
Application 已决定 fatal。supplemental owner 必须先安全 retire 受影响 target/window，再产生 typed
`SupplementalPresentationFault` 给 product policy；只有 report 处理本身破坏 invariant、无法完成 cleanup，
或遇到 device-global terminal 时才从 callback 返回 Err。M1 lab 的 policy 是显示 fault diagnostic、关闭
故障 aux、main 继续；future Editor 的 redock/close-panel/error UX 不在 M1 内决定。

最终命名可按现有 render lifecycle vocabulary 调整，但必须保留三个能力：明确 ownership、收集 target、
一次完整 frame result。实际 recording 继续由既有 `IRenderPath::BuildFrameGraph()` 拥有；
`RenderPathFrameContext` 增加本批 acquired/unavailable target view。不要把 `ImGuiViewport*` 或
panel ID 放进 Application API。

`IRenderPath::HandleEvent()` 继续处理实际 event；Application 先用 supplemental contract 判断非 primary
window 是否属于该 path。live 但无人认领的 window-targeted event 是 architecture diagnostic，不能落入
global Input。

`CollectPresentationTargets()` 的返回值由 Application 在 Begin 前交叉验证：每项 unique/live、role 为
Follower、不得等于 primary，且 target info 的 WindowId 必须满足该 owner 的
`OwnsSupplementalWindow()`。这既防止 aux owner 注入 primary，也防止 Window 与 target 两张 registry
各自正确但配对错误。

### 9.3 Event routing

每帧事件顺序：

1. Platform Poll；
2. process Quit 进入 app close；
3. primary close 进入现有 `OnCloseRequested`；
4. supplemental close/resize/focus/input 只交 owning render path；
5. primary UI/render path 先消费 input；
6. 只有未消费 primary input 才进入 `Input::ApplyEvent`；
7. primary resize coordinator 只观察 `primaryWindowId`；
8. aux resize 由 supplemental owner 标记对应 target pending extent；
9. primary focus lost 时 global Input 通过明确 `ReleaseAllForFocusLoss` 清除 down/modifier state，并为
   原本按下的键/按钮产生本帧 released fact；aux key-up 不用于偷偷修补 primary state；
10. 任一 owner **处理错误/invariant Err** 按当前 frame error 链上浮，不改成 PassThrough 后继续误触发；
    已安全收口的 typed supplemental fault 是 product fact，不与处理失败混为同一个 Err。

现有 “`HandleEvent` Err 只 warning + PassThrough” 对 aux owner 不安全：如果 ImGui adapter 已失败，
同一按键再进入全局 Input 会造成双重行为。M1 对 supplemental event 采用 fail-closed；primary 旧行为是否
迁移另行按现有产品 contract 审核，不借 M1 无关扩大。

### 9.4 一次 frame transaction

最终顺序：

```text
Poll/route events by WindowId
  -> BeginRenderFrame
  -> render path Tick
       -> ImGui NewFrame / DGUI
       -> ImGui::Render
       -> ImGui::UpdatePlatformWindows
       -> check callback sticky error
  -> collect primary + eligible supplemental targets
  -> RHIDevice::BeginPresentationBatch
       -> none acquired: dispatch Inactive report + normal no-submit cleanup + paced idle
       -> one or more acquired:
            get one device frame slot
            Build one FrameGraph with explicit target availability
              -> main/offscreen passes
              -> all acquired supplemental presentation passes
            execute one graph/command list
            one command-list End
            one SubmitAndPresent
            track one common GPU progress
            dispatch Submitted report (begin availability/failures + per-target outcomes)
            retire lifecycle/physicalized/UI resources
            map primary outcome to RenderFrameCompletion
```

`RenderPathFrameContext` 必须能查询本批次 acquired/unavailable/failed targets 与 primary availability。禁止 render path
继续默认 `Swapchain` 总可用：

- primary acquired：正常记录 primary presentation pass；
- primary unavailable、aux acquired：允许 offscreen work 与 aux UI passes，禁止引用 primary attachment；
- primary acquire failed：先对任何 Active sibling 完成 submit/abort 与 tracking，再把 primary Error
  映射为 S1 startup Err 或 post-ready runtime Err；
- all unavailable：不建立 RHI frame；仍向 supplemental owner 发送一次 Inactive report，finalized
  UI/lifecycle 走 S1 定义的正常无提交收口，再进入 paced idle；
- no target acquired 但存在 failed acquire：先走同一正常无提交收口，再按 primary/aux owner 上浮
  primary failure；aux failure 作为 typed supplemental fault 交 owner，owner 处理失败才上浮 Err；不得把
  failure 当 unavailable 重试；
- graph build/execute/recording 失败：只要 batch Active，就必须 Abort batch；
- submission 后任一通知失败：先完成 GPU tracking/lifecycle retirement，再上浮 error，不能丢 progress。

Inactive/Submitted report callback、typed fault delivery 或 diagnostic sink 任一步失败，都不能短路本帧
finalized UI discard/commit、batch terminalization 或 GPU tracking；先完成可证明 cleanup，再返回保留 root
cause 的 Err。

### 9.5 Primary readiness 与 minimized/idle

S1 的 `RenderFrameCompletion` 只由 **primary target** 决定：

- primary `PresentedTarget` 且 extent 匹配，才可能推进 S1 handoff；
- aux Presented 不能让 primary Ready；
- primary out-of-date/occluded 仍是 `RenderFrameNotPresented`；
- S1 pre-ready 阶段 multi-viewports 尚未启用，因此正常情况下 request set 只有 primary；
- future UI 只有在 `Ready` terminal、Splash 关闭和 timing reset 后才可 Required-enable。

当前 `if (primaryWindow.IsMinimized()) skip render` 改为：

- 只要任一 target eligible，就允许 render batch；
- primary minimized、aux visible 时继续绘制 aux；
- 全部 hidden/minimized/occluded 时不 busy-spin，使用 Platform event wait 或有界低频 probe；
- event wait 唤醒后必须回到唯一 Poll/route path；不能在 idle 分支建立第二个 SDL event converter；
- 是否暂停 simulation 仍是 product policy，不由 RHI target 数量暗中决定。

### 9.6 Primary 与 aux failure policy

| 失败 | pre-ready primary | post-ready primary | auxiliary |
|---|---|---|---|
| out-of-date/resize | 保持 gate Running、重建 | 正常重建 | 只重建该 target |
| minimized/occluded | paced wait | paced wait | 从 active request 暂时排除 |
| surface lost | 按 S1 policy 重建或 startup Err | runtime error/recreate policy | adapter safe-boundary recreate；失败 sticky |
| target creation failure | 不适用，primary factory Err | fatal product error | 不直接触发 process quit；hidden rollback + typed supplemental fault |
| target present failure | startup Err after tracked cleanup | runtime error | owner-local teardown + typed fault；不伪造 Presented |
| device lost | startup Err | fatal runtime | batch-global，同上 |

M1 不设计未来 Editor 的错误弹窗或“故障 panel 自动 redock”语义。接口保证 fault 不会被吞、Platform 不会
把它改成 process quit、不会误关/污染 primary，也不会提前释放 GPU/Window；future UI 计划必须消费 typed
fault 并决定 redock、关闭 panel、禁用 viewports 或提升为 fatal。没有 product handler 时 fail closed，不能
静默继续。

## 10. Dear ImGui multi-viewport adapter

### 10.1 Activation policy

`ImGuiBackend` 增加显式策略：

```cpp
enum class MultiViewportPolicy : std::uint8_t {
    Disabled,
    Required,
};
```

- 默认 `Disabled`，保持当前 Editor、Project Manager、runtime 与 tests 的单窗口行为；
- `Required` 必须同时拿到 Platform、primary Window、primary target、surface intent、RHI capabilities；
- `Required` 还必须验证 Platform 在进程启动创建时已选择 `PointerRoutingPolicy::CrossWindowDrag`；这是
  Platform 的 creation-time 全局策略，不能由 ImGui backend 在运行中改 SDL hints 冒充；
- 任一 capability 不满足时 Initialize/Enable 返回 Err，不能静默关掉 viewports 后继续；
- policy 只能在无 active/finalized UI frame 的安全边界切换；
- 从 Disabled -> Required 时先安装 platform/renderer callbacks 与 main viewport records，全部成功后才设置
  `PlatformHasViewports`、Windows required 的 `HasParentViewport`、`RendererHasViewports` 和
  `ImGuiConfigFlags_ViewportsEnable`；
- 从 Required -> Disabled 时先 `ImGui::DestroyPlatformWindows()` 并收口 target/window，再清 flags/callbacks；
- 当前 Editor 产品不调用 Required；lab 创建 Platform 时显式选择 `CrossWindowDrag` 并调用 Required。
  未来新 UI 也必须在 Application 创建 Platform 时先选该 policy，但仍只在 S1 Ready 后打开 ImGui
  viewport flags。提前选择 pointer policy 本身不创建 aux window，也不让 aux 参与 Loading readiness。

不存在 `BestEffort`。调用方若选择 Required，就必须面对 unsupported/error。

### 10.2 Backend state

当前 IME 独占 `io.BackendPlatformUserData` 的设计改为：

```text
ImGuiBackendPlatformState
  -> Platform*
  -> primary borrowed Window/WindowId
  -> WindowId -> ImGuiViewport* lookup
  -> monitor snapshot
  -> cursor/mouse capture state
  -> focused IME WindowId + IME data
  -> first sticky callback Error
  -> bounded viewport retirement queue

ImGuiBackendRendererState
  -> RHIDevice*
  -> borrowed primary PresentationTargetHandle
  -> auxiliary PresentationTargetDesc
  -> per-format pipeline/aggregate-buffer renderer
  -> shared callback-error/retirement bridge

ViewportPlatformData
  -> borrowed main Window* OR owned auxiliary Window
  -> last-known logical position/size/DPI
  -> requested activation
  -> presentation lifecycle {Hidden, AwaitingFirstPresent, Visible, Minimized, Retiring}
  -> request eligibility {AwaitingFirstPresent, Visible}

ViewportRendererData
  -> borrowed primary target OR owned auxiliary target
  -> target retirement ticket
  -> last acquired format/extent
```

`io.BackendPlatformUserData` 指向 platform state，`io.BackendRendererUserData` 指向 renderer state；
二者由同一个 `ImGuiBackend::Impl` root 按明确顺序拥有，不能各自 delete 同一 mailbox/retirement data。
`viewport->PlatformUserData` 与 `RendererUserData` 分别拥有上述 record。

main viewport：

- Window 与 target 都是 borrowed；
- shutdown callbacks 只清 ImGui record，不 release/destroy primary；
- `PlatformHandle` 指向稳定 backend record，`PlatformHandleRaw` 只在平台 contract 允许时放 native
  handle；
- 不把 packed WindowId 强转成持久 pointer。

secondary viewport：

- Platform data 真正拥有 move-only Window lease；
- Renderer data 真正拥有 target handle，release 后转 retirement ticket；
- renderer destroy 必须先于 platform destroy；
- redock 与 aux close 走同一 deterministic teardown。

### 10.3 PlatformIO callbacks

按仓库锁定的 ImGui header 实现并测试：

- `Platform_CreateWindow`
- `Platform_DestroyWindow`
- `Platform_ShowWindow`
- `Platform_SetWindowPos` / `Platform_GetWindowPos`
- `Platform_SetWindowSize` / `Platform_GetWindowSize`
- `Platform_GetWindowFramebufferScale`
- `Platform_SetWindowFocus`
- `Platform_GetWindowFocus`
- `Platform_GetWindowMinimized`
- `Platform_SetWindowTitle`
- `Platform_SetWindowAlpha`
- `Platform_UpdateWindow`（若需要 bookkeeping）
- `Platform_GetWindowDpiScale`
- `Platform_SetImeDataFn`
- renderer `CreateWindow/DestroyWindow/SetWindowSize`

Windows required path 的 `Platform_UpdateWindow` 必须处理 viewport parent 变化：把 upstream
`ParentViewportId` 经 adapter lookup 转成 typed parent WindowId，再调用 public Window parent contract；
parent 缺失/stale 是 callback fault。只有该闭环可用时才 advertise `HasParentViewport`，disable/shutdown
与其他 viewport flags 一起清除。

`Platform_RenderWindow/SwapBuffers` 与
`Renderer_RenderWindow/SwapBuffers` 不作为产品 frame owner。Duct 在自己的
`RenderFrameTransaction` 中 recording/present，因此不盲调
`ImGui::RenderPlatformWindowsDefault()`。`Platform_CreateVkSurface` 也保持未安装：Vulkan surface
由 Duct RHI 的 `CreatePresentationTarget(Window, desc)` 拥有，不能通过 ImGui callback 泄漏 native
Vulkan ownership。

保持 ImGui 的 callback 调用顺序，但 native visibility 采用明确的 first-present 延迟：

```text
Platform_CreateWindow (hidden)
  -> set pos/size/title/parent
  -> Renderer_CreateWindow (RHI target)
  -> Platform_ShowWindow callback (latch request; remain hidden)
  -> next Duct presentation batch includes AwaitingFirstPresent target
  -> target Presented
  -> safe-boundary Window::Show(requested activation)
  -> Visible
```

main viewport 已由 S1 handoff 证明可见，不走这条 aux first-show 状态机。若一个 aux 在首次 Presented 前
redock/close，直接销毁 hidden viewport；不得为了满足 callback 顺序先闪出空窗口。

销毁顺序：

```text
Renderer_DestroyWindow
  -> release target / obtain ticket
  -> Platform_DestroyWindow
       -> Window::BeginRetirement (hide + remove live event lookup)
       -> transfer Window to retirement queue
  -> ticket retired
  -> actual Window destruction
```

### 10.4 Void callback error mailbox

ImGui callbacks不能返回 `Result`。禁止 log 后继续或抛异常跨 C callback。backend 保存
`ImGuiViewportCallbackFault {stage, optional WindowId, Error, rollbackComplete}`，safe boundary 消费为
`NoFault | RecoveredAuxiliaryFault | FatalBackendFault`：

1. backend state 保存 first-error-wins sticky `Error`；
2. mutating callback 失败后把 record 标为 Failed，不再做后续 native mutation；
3. Renderer_CreateWindow 未提交 live target 时，Platform_ShowWindow 必须 no-op；partial window 始终 hidden，
   等 safe-boundary teardown；
4. mandatory getter 失败时 latch 原始 Error，并只返回创建成功后缓存的 last-known value；
5. 若连 last-known value 都不存在，返回安全值只为让 ImGui 本次调用栈退出，绝不把它当成功事实；
6. `UpdatePlatformWindows()` 返回后，Duct 立即 `ConsumeCallbackFault()`；
7. 只有 partial resource 全程 hidden、owner map 未发布、rollback/retirement 已可证明时，才可返回
   `RecoveredAuxiliaryFault`；它必须作为 typed supplemental fault 交 product policy，不能只 log；
8. main record/shared state 损坏、device-global failure 或 rollback 无法证明时返回 `FatalBackendFault`，
   render path Err 只在完成 cleanup 后上浮；
9. recoverable fault 不自动清 `Required` flags、不 silent 切 Disabled，也不替 future UI 猜 panel redock 语义；
10. related cleanup errors附加到 root Error，不覆盖首个原因；同一次 callback batch first-error-wins，
    safe-boundary 消费后才能开始下一批 incident。

可恢复 fault 的交接不是一条日志。`duct_imgui_backend` public seam 增加不暴露 ImGui 类型的 owned DTO：

```cpp
enum class SupplementalPresentationFaultStage : std::uint8_t {
    PlatformWindowCreate,
    PresentationTargetCreate,
    Acquire,
    Present,
    Retirement,
};

struct SupplementalPresentationFault {
    SupplementalPresentationFaultStage stage;
    std::optional<platform::WindowId> windowId;
    std::optional<rhi::PresentationTargetHandle> target;
    Error failure;
};

auto ImGuiBackend::TakeSupplementalPresentationFaults()
    -> std::vector<SupplementalPresentationFault>;
```

队列有界、safe boundary 每帧 drain；overflow 表示 product 已违反消费 contract，升级为 FatalBackendFault。
runtime IDs 只用于当次关联，禁止持久化。future Editor 在 backend 上层用自己的 stable panel/document ID
决定 redock/close/提示；M1 lab 只把 DTO 显示在 diagnostic overlay 并关闭故障 aux。

创建 callback 采用内部 two-phase commit：Window 与 target 都成功后才发布 live lookup。任何 partial
failure 在 callback 内完成可证明的局部 rollback，再由 mailbox 上浮。

这里的 “live lookup” 指 ImGui adapter 的 viewport-owner lookup，不是 Platform registry：
`Platform_CreateWindow` 成功时 Platform 必须立即登记 typed WindowId，随后 renderer callback 才能借该
Window 创建 target。两次 callback 都在 Platform owner thread、同一次 `UpdatePlatformWindows()` 调用栈
内完成，而 `PollEvents()` 不得重入；因此 partial hidden Window 在 commit/rollback 前不会进入产品 event
routing。若未来改变 event-pump/thread 模型，必须重新设计这条原子边界，不能依赖当前时序巧合。

### 10.5 Event、mouse、focus 与 IME

- event 先按 `WindowId` 查 viewport；无 owner 不喂给 ImGui；
- aux close 设置该 viewport 的 `PlatformRequestClose`，不立即销毁 native Window；
- move/resize 设置对应 `PlatformRequestMove/PlatformRequestResize`；
- multi-viewports 下 mouse position 使用 virtual-desktop absolute logical coordinates；
- 平台能准确识别 hovered window 时调用 `io.AddMouseViewportEvent(viewportId)` 并设置
  `HasMouseHoveredViewport`；否则 flag 必须清除；
- drag 跨窗口所需 mouse capture 由 Platform capability 实现；Wayland 不伪造；
- mouse button/drag 状态驱动 `Platform::SetPointerCapture`；结束、focus loss、callback failure 与
  shutdown 都必须 release，不能遗留 process-global capture；
- focus event target 到 viewport，key/text 只接受 owning window；
- cursor 根据 hovered/focused viewport 更新，但 SDL process-current cursor 仍只有一个 owner；
- IME callback 必须使用传入 viewport/focused window，先停止旧 Window text input，再在新 Window 设置
  candidate rect/start input；multi-viewport 下把 ImGui desktop-space `InputPos` 减去该 viewport logical
  `Pos` 转成 Window-local logical rect，不能直接把全局坐标传给 SDL，也不得继续总是操作 main Window；
- `BackendPlatformUserData` 的 unified state 同时拥有 IME，避免第二次覆盖。

### 10.6 Monitor 与 DPI

`ImGuiPlatformIO::Monitors` 每次 display topology generation 变化时由 Platform snapshot 重建。
每个 viewport 分别查询：

- logical position/size；
- integer framebuffer scale（按当前 ImGui callback contract）；
- monitor DPI scale；
- actual framebuffer extent。

这两个 scale 不得混写：仓库锁定的 ImGui 1.92.8 header 要求
`Platform_GetWindowFramebufferScale` 返回整数 per-axis density；Windows 通常为 `(1,1)`。150% 等内容缩放
由 `Platform_GetWindowDpiScale`/SDL display scale 的浮点值表达，不得把它 round 成整数；最终 RHI extent
仍以 `SDL_GetWindowSizeInPixels`/等价 Platform query 的实际像素为准。

M1 保证窗口几何、pointer、scissor、render extent 与 DPI event 正确，但不借此重做现有 DGUI
theme/font policy。一个 ImGui context 的 mixed-DPI font sharpness 仍需要未来 UI owner 决定
`ConfigDpiScaleFonts/ConfigDpiScaleViewports`、font atlas density 与 theme metrics。M1 必须：

- 暴露 truthful per-viewport DPI facts；
- 给 future UI 留 safe-boundary font/style policy callback；
- lab 验证 100%↔200% monitor 拖动不出现错位、裁剪或错误 swapchain extent；
- 不声称当前 Editor 已完成 mixed-DPI visual polish；
- 不为解决字体问题修改受保护 Editor 视觉。

### 10.7 Multi-viewport rendering

当前 `ImGuiBackend::Render()` 一次消费 main `ImDrawData`。改为一个 finalized packet：

```text
UiBackendFinalizedFrame
  -> one serial/token
  -> main viewport draw data
  -> secondary viewport draw data list
  -> target mapping snapshot
```

recording contract：

1. `ImGui::Render()` 后调用 `UpdatePlatformWindows()`；
2. `BuildFrameGraph` 根据 context 只为本批次 acquired targets 生成 render request，并为每个 target
   import explicit presentation output/add graphics pass；
3. backend 建立 move-only `UiViewportRecordingSession`，为 finalized packet 中每个 viewport 建立
   `Pending` record，再统计本批 acquired render requests 的 vertex/index 总量；
4. 每个 RHI frame slot 的 upload buffer 一次 grow、一次 pack，禁止逐 viewport 覆盖；
5. 各 FrameGraph pass 用自己的 `DisplayPos`、`FramebufferScale`、target extent 与 clip rect；
6. pipeline cache 以真实 target color format 为 key，不能拿 primary format 渲染全部窗口；
7. graph execute 在同一 command list 依次记录各 target 的 transition/clear/draw/present transition；
8. 未进入 acquired set 的 viewport 必须在 session 中明确标为 `DroppedUnavailable/Ineligible` 并保留
   原因；单个 pass 只把对应 acquired viewport 标为 `Recorded`，不得提前消费 finalized token；
9. graph 全部 execute 成功后，既有 `PrepareRenderFrameSubmission` 边界验证 finalized packet 的每个
   viewport 都已 `Recorded` 或明确 dropped，再 exactly-once commit finalized token；
10. graph compile/execute/partial-pass failure 由 lifecycle abort/discard 整个 session；已 recording 的
    command list 随 active batch Abort，不留下半消费 UI frame；
11. 所有 viewport draw 对同一 render serial/common GPU progress 退休。

Inactive batch 必须 exactly-once discard 整个 finalized token；在上一 token 未 commit/discard 前禁止下一次
`NewFrame()`。这样 minimized/out-of-date viewport 不会把 raw `ImDrawData` 指针悬到下一帧，也不会被误算成
已提交 GPU work。

ImGui texture registry 的 unregister/replace 必须等覆盖全部主/辅 viewport draw 的 common progress
retire。不能在 primary Present 后先通知 retired，而 aux GPU draw 仍在执行。

### 10.8 Shutdown

Required mode shutdown：

1. 禁止新 frame/event callback；
2. 如果 active/finalized UI frame 存在，按 lifecycle abort/discard；
3. `ImGui::DestroyPlatformWindows()`；
4. renderer callback release all aux targets；
5. platform callback transfer/close all aux windows；
6. drain retirement tickets；
7. clear PlatformIO handlers、backend flags、BackendPlatformUserData 与 BackendRendererUserData；
8. 清 main borrowed records；
9. destroy renderer/font/texture/backend state；
10. 最后 destroy ImGui context。

析构时发现 live aux target/window、active callback 或未完成 ticket 是 invariant failure；不得靠
`noexcept` destructor 静默泄漏。

## 11. 向后兼容与未来接缝

### 11.1 当前产品兼容

1. `MultiViewportPolicy::Disabled` 是默认值；当前 Editor/PM/runtime 不产生第二个 OS window。
2. primary `window` pointer 保留并明确化，不要求现有 render path 立即改成多窗口 UI。
3. config 缺 multi-window 字段时保持 Disabled；M1 不新增用户可见 setting。
4. primary close、input、resize 和单窗口视觉在 Disabled 下必须与当前行为一致。
5. RHI 是一次性 source migration，不承诺旧 C++ ABI；不保留 v2 wrapper。
6. `kRhiApiVersion` 从 2 升到 3 只做一次；S1 typed Present 与 M1 multi-target 同时进入。
7. Vulkan/D3D12 都必须完成，不能只让 Vulkan viewports 工作后把 D3D12 留成 fallback。
8. Dear ImGui docking-branch viewport API 只封装在 `duct_imgui_backend` private files；Duct public headers
   不暴露 ImGui types。vendor baseline 改变时必须重新跑 callback/lifecycle checklist，缺字段直接编译失败，
   不用版本宏静默跳过能力。

### 11.2 Persistence

M1 不修改当前 layout persistence。未来新 Editor UI 若持久化 detached panels，只能保存：

- product-owned stable panel/document ID；
- dock relation；
- logical desktop geometry；
- display affinity 的可迁移描述；
- layout schema/version。

不得保存：

- `WindowId`；
- `SDL_WindowID` / native handle；
- `ImGuiViewportID`；
- `PresentationTargetHandle`；
- swapchain image index。

显示器消失、DPI 改变或 geometry 越界时，future layout owner 负责 versioned migration 和 clamp；Platform
只提供 truthful display snapshot。当前 Workbench layout、panel registry、Project Manager 与 custom
chrome 均是受保护范围。

### 11.3 Forward compatibility

| Future capability | 正确接入点 | M1 决策 |
|---|---|---|
| 新 Editor UI panels | product panel registry + ImGui docking | M1 不创建 panel |
| detached layout restore | future versioned layout owner | 不复用 runtime handles |
| multiple scene/game viewports | FrameGraph explicit presentation target 或 offscreen texture | 不为 ImGui 写特例 singleton |
| HDR/per-monitor formats | target-local info + renderer pipeline cache | 不假设所有 target 同 format |
| render thread | RHI batch owner transfer/scheduler | M1 保持现有 single-owner，不建临时线程 |
| Linux X11 | capability + Vulkan real test | 通过后 opt in |
| Wayland | upstream/protocol 能提供所需 absolute positioning 后重审 | 当前 explicit unavailable |
| multi-adapter windows | 新 device-group/resource-sharing architecture | 不为跨 GPU 静默创建第二 device |
| transparent tool windows | explicit surface/compositor capability | M1 lab 使用 opaque windows |
| remote/embedded editor | 新 platform/presentation adapter | 不序列化 in-process handles |

## 12. 一体化执行顺序

本规格不是 S1 之后随意追加的独立尾巴。总顺序由母计划固定：

```text
S1-0 startup handoff proof
  -> M1-0 multi-window presentation/pacing proof
  -> S1-P backend selection + surface intent
  -> M1-A Platform identity/registry/events/capabilities
  -> S1-A startup transaction
  -> S1-B bootstrap identity/outcome
  -> [S1-C + M1-B] one atomic RHI v3 migration
  -> S1-D startup presentation + Window visibility
  -> S1-E Loading product handoff
  -> M1-C Application multi-window frame/event seam
  -> M1-D ImGui viewport adapter
  -> M1-E engine-only lab + full certification
```

原子边界 `[S1-C + M1-B]` 的意思：

- 可以拆多个可 review commits；
- 但任何 commit/branch completion point 都必须 build；
- 最终不能合入“v3 仍隐含单 swapchain”或“multi-target API 已落地但 Application 仍调用旧 BeginFrame”
  的半迁移；
- version、public headers、两个 backend、mock、Application transaction、tests 与 architecture docs
  同时闭合。

### 12.1 RHI v3 单次 public cutover 协议

“原子迁移”不等于把全部工作挤进一个无法审查的巨型 commit；它表示 **public frame protocol 只翻转一次**。
执行必须按以下三段组织，并在提交说明中标明当前所处阶段：

1. **Private scaffolding：** 先在 backend-private/internal 文件中加入 target registry、native
   acquire/present classifier、per-target sync/retirement primitives 与纯单元测试；这些提交继续让 v2 成为
   唯一 product/public frame path，不新增第二套可由产品调用的 public Begin/Submit protocol，也不让
   production 依赖 probe helper；
2. **Public cutover：** 在一个 buildable cutover commit 中同时切换 `kRhiApiVersion`、public headers、
   Vulkan/D3D12 implementations、dispatch/factory、FrameGraph attachment/physicalization、mock、Application
   transaction、S1 primary readiness 和直接消费者；同一 commit 删除 v2 implicit signatures/attachments，
   不用 deprecated alias、compat wrapper 或“先保编译”的双路 dispatch；
3. **Closure/certification：** cutover 后的每个 commit 仍必须 build；运行全仓旧符号审计、one-target/four-target
   contract、双 backend GPU integration、archmap/docs 和 include-boundary checks。只允许修复新 v3 路径，
   不得恢复 v2 shim。任何 review/merge/交接 completion point 都必须已经通过本段完成门。

允许在 cutover 前用多个小 commit 吸收 backend 私有复杂度；不允许把“新 public API 已声明但任一 backend、
mock、FrameGraph 或 Application 尚未迁移”的中间状态提交为可交接节点。如果完成 private scaffolding 后仍
无法形成一次 buildable public cutover，停止 S1-C/M1-B，重新收窄 scaffolding 或修订 contract，不能靠
临时 adapter 穿过门禁。

## 13. 分段执行计划

### M1-0 — Native multi-window presentation feasibility

目标：冻结 public API 前证明一个 device/queue、1/2/4 个 native windows、一次 graphics submit 和可接受
present pacing 在 Windows Vulkan/D3D12 都可行。

允许改动：

- `labs/multi_window_presentation_probe/**`
- `labs/CMakeLists.txt`
- `docs/reference/multi-window-presentation-probe-baseline.md`

probe 可使用隔离的实验性 native/backend code；production 不依赖它，M1-B 落地后不把 probe helper
复制进 engine。按顺序：

1. 给 probe 嵌入与 S1-D 目标一致的 Per-Monitor V2 manifest contract；这只是 proof prerequisite，
   不冒充尚未落地的 Editor product manifest；
2. SDL3 创建 main + 1/3 aux hidden windows；probe-local 明确选择 Vulkan-surface 或
   native-handle-only 路线以模拟 S1-P 的目标语义，但不依赖尚未执行的 S1-P production API；
3. 创建一个 device/queue 与 per-window swapchain；
4. 一次 command submission 清出每个窗口不同颜色，再按冻结顺序 Present；
5. 测 1/2/4 窗口的 CPU/GPU timing 与实际 present mode；
   注入最后一个 follower `VK_NOT_READY/VK_TIMEOUT`，证明不会把前面 targets 回滚或产生 N 倍 wait；
6. 测 aux resize、minimize、occlusion、close、快速 destroy/recreate；
7. 测两个 monitor 的负坐标、100%/200% DPI、不同 refresh；
8. 记录 Vulkan overall + per-swapchain result、DXGI 每个 HRESULT；
9. 证明 target resources 先于 Window 销毁；分别记录 graphics completion 与 WSI present completion，
   探测 Vulkan per-present completion capability，并对比 PollOnly、显式 safe-point present-queue drain 与
   错误 hidden wait-idle 路线，记录 drain worst-case hitch；
10. 无可轮询 completion 且 drain 成本不可接受时，把 Required multi-viewports 冻结为该设备 unavailable；
11. 每个 backend 测 hidden aux 首次 Present 后才 Show，逐帧录屏/像素取证无黑白 flash，Show 前后
    extent/surface stable；
12. 把 batch/pacing/retirement/first-show 证据回写本规格。

`docs/reference/multi-window-presentation-probe-baseline.md` 是环境作用域明确、可重复追加的证据账本。
每个 backend/scenario run 至少记录：

- stable run ID/UTC time、repo commit + dirty status、CMake preset/options、完整 build/run 命令、
  compiler/toolset/Windows SDK 与 probe build identity；
- Windows build、GPU adapter name/vendor/device ID、driver version；
- Vulkan loader/API version、实际启用的 WSI extension/feature、queue family 与 present mode；或 D3D12
  feature level、DXGI swap effect/flags、frame-latency waitable policy 与 actual present mode；
- monitor topology、每屏 refresh/DPI/坐标，以及 1/2/4 visible-window scenario；
- CPU frame time、每个 acquire/Present duration、GPU completion、WSI destruction-safe completion、显式
  drain hitch 的 median/p95/max 和原始样本/artifact 路径；
- validation/debug-layer 原始输出、逐帧录屏/截图与失败注入结果；原始数值优先存 CSV/JSON；每个 artifact
  记录 repo-relative locator 或 durable URI、capture tool/version 和 SHA-256，本机临时绝对路径不能作为
  唯一证据；
- 最终 capability 裁决、采用的 pacing/retirement mode、不可用原因和 fallback safe-point policy。

这里的“WSI completion”必须按用途记录：Vulkan present fence 可作为规范允许的 swapchain destruction-safe
证据，但不等于 scanout；present-id/wait、DXGI waitable object 或其他机制分别记录其真实保证，不能压成一个
`presented=true`。证据只认证所记录的 OS/driver/runtime/capability 组合；环境或策略变化后必须重跑，单机
绿色结果不能冒充所有 Windows 设备认证。dirty-tree run 只能用于诊断；冻结 M1-B contract 的准入 run
必须在可检出的 clean commit 上重跑。阈值仍由 baseline 实测后冻结，本规格不预填性能数字。

完成门：

- Vulkan/D3D12 都能 1 submit 驱动 4 targets；
- 没有近似 N 倍 refresh stall；
- aux close 不影响 main；
- 无 surface/swapchain/window lifetime validation error，retirement ticket 有 GPU + WSI 双证据；
- fallback retirement 不会永久 pending；任何 shared queue drain 都只发生在显式 safe point 且有 timing
  evidence，否则 capability 为 unavailable；
- hidden aux 的 first Presented -> Show 无空 backbuffer flash，Show 不破坏 surface/extent；
- evidence ledger 字段完整，命令、机器/driver/capability 与原始 artifacts 可复核；
- 证据足以冻结 M1-B contract。

任一 backend 失败，停在 proof，不先铺 production API。

### M1-A — Platform identity、registry 与 targeted events

主要改动：

- 新增 `engine/platform/window_id.h`
- 新增/扩展 platform display/capability value types
- `engine/platform/platform.h`
- `engine/platform/window.h`
- `engine/platform/event.h`
- `engine/platform/sdl3/platform_sdl3.cpp`
- `engine/platform/sdl3/window_sdl3_internal.h`
- `engine/platform/sdl3/window_sdl3.cpp`
- `engine/platform/sdl3/sdl3_event_converter.h/.cpp`
- 新增 backend-private window registry
- platform/platform_sdl3 unit tests 与 CMake

按顺序：

1. 先写 WindowId generation/stale/move/destroy tests；
2. 抽纯 registry policy，建立 SDL ID ↔ typed ID 与 tombstone/poll epoch；
3. `Event` 一次迁移为 typed ID，更新所有 producers/mocks/tests；
4. 改 `ShouldQuit`：只接受 process Quit；
5. Window 暴露 identity、position、visibility/focus/title/opacity/parent/pointer-input mode；
6. 复用已由 S1-P 落地的 surface intent；在最终 public vocabulary 中与后续 S1-D 的 deferred
   visibility 对齐，但 M1-A 不提前宣称或实现 S1-D 的 prepared-show/readiness 能力；
7. 加 display snapshot 与 capability query；
8. 增加 default-preserving PointerRoutingPolicy 与 global pointer/capture API，CrossWindowDrag 才设置
   对应 SDL global policy；
9. 增加不取走 queued event 的 bounded `WaitForEvents`，仍由 PollEvents 唯一转换；
10. 增加 WindowMoved、pointer enter/leave 与需要的 minimized/restored targeted lifecycle events；
11. mouse event 增加 local/desktop position validity，保持旧 Input 读取 local；
12. 实现按 WindowId 的有界保序 coalescing/event-budget diagnostics；
13. 更新所有 close/resize/input source audits；
14. 更新 platform architecture planned multi-window 段，删除 BroadcastEvent 方向。

完成门：不接 RHI/ImGui，仅用两个普通 SDL windows 已能证明 targeted close/resize/input；关闭 aux
不会设置 Platform quit，stale event 不会命中新 Window。

### M1-B — RHI v3 presentation target/batch（与 S1-C 原子）

主要改动：

- `engine/rendering/rhi/rhi_handles.h`
- 新增 `engine/rendering/rhi/rhi_presentation.h`
- `engine/rendering/rhi/rhi_device.h`
- `engine/rendering/rhi/rhi_rendering.h`
- 删除/收敛 `rhi_swapchain.h` 的 implicit public 语义
- RHI dispatch/factory
- FrameGraph presentation import/output/physicalization contracts
- Vulkan device/swapchain/frame executor/target registry
- D3D12 device/frame executor/per-target swapchain registry
- FrameGraph/RHI command-list attachment consumers
- `tests/shared/rendering/mock_rhi_device.h`
- rendering/vulkan/d3d12 unit + integration tests
- S1-C Application frame-completion consumers

按顺序：

1. 先完成 12.1 的 private scaffolding：两个 backend 的 registry/classifier、target-local
   sync/retirement、device-frame-ring 解耦与不依赖新 public protocol 的纯单元测试；每个 scaffolding commit
   继续走 v2 唯一产品路径；
2. 在同一个未拆分的 cutover change set 中先写 public contract compile/unit tests：stale target、duplicate
   request、Inactive/Active、exactly-once terminalization、per-target outcome；
3. 在该 change set 新增 target handle/desc/info/factory result，并迁移 primary factory；
4. 同时把 implicit Swapchain attachment、`ImportBackbuffer`、output kind 与 `GetSwapchain` query 改为
   explicit target；
5. 接通 Vulkan per-target surface/swapchain/sync 与 batch acquire/one submit/multi-present；
6. 接通 D3D12 per-target HWND/swapchain/RTV/state 与 one execute/one signal/multi-present；
7. 接通 target-local resize/recreate/status classifier，以及 release ticket/retirement queue 与
   PollOnly/explicit AllowPresentQueueDrain service；normal close 不 wait-idle，也不产生永不完成的 fallback ticket；
8. 在同一 cutover change set 迁移所有 RHI implementations、mocks、labs、FrameGraph、Application 与 S1
   primary-only readiness；primary 从 one-target batch outcome 构造 typed readiness；
9. 删除旧 API/implicit Swapchain，设置 `kRhiApiVersion = 3`；只有整个 change set build/test 后才形成一次
   public cutover commit，不把步骤 2-8 的任何中间工作树状态作为 commit/交接点；
10. cutover 后执行 closure：静态审计旧 API/implicit Swapchain 为零，运行 one/four-target contract、两个
    backend 真 GPU integration、docs/ArchMap/include-boundary checks；失败只修 v3，不恢复 shim。

完成门：one-target S1 与 four-target M1 使用同一 public API；所有 submission 都有一个 common progress
和完整 target outcome 集；旧 `BeginFrame/OnFramebufferResize/GetSwapchain/implicit Swapchain` 调用为零。

### M1-C — Application event/frame/lifetime seam

主要改动：

- `engine/application/engine_context.h/.cpp`
- `engine/application/internal/application_internal.h`
- `engine/application/application.cpp`
- `engine/application/event_routing.h/.cpp`
- `engine/application/game_loop.cpp`
- `engine/application/window_resize_coordinator.h/.cpp`
- `engine/platform/input.h/.cpp`（primary focus-loss reset contract）
- `engine/application/render_path_runtime_contract.h/.cpp`
- `engine/application/internal/render_frame_transaction.h`
- `engine/application/render_frame_transaction.cpp`
- product render driver 与 tests

按顺序：

1. EngineContext 加 Platform/primary IDs/target 并固定 validation；
2. primary resize coordinator 按 WindowId 过滤；
3. 新增 optional supplemental presentation contract，factory create 时捕获；
4. 重写 event routing table，aux input 不进 global Input；
5. 增加 primary focus-loss input reset，防止跨窗口 key/button stuck；
6. transaction 收集 target、begin batch、传 acquired set；
7. main FrameGraph 改为显式 primary availability；
8. `RenderPathFrameContext` 暴露 acquired/unavailable target view，由同一次
   `BuildFrameGraph` 添加 main/aux passes；
9. Inactive 也分发完整 supplemental frame report；submission 后先跟踪 common progress，再分发包含
   begin availability/failures 与 target outcomes 的 Submitted report；
10. 每个 safe boundary 调 PollOnly retirement service；DrainRequired 只能按 device-frozen/product-approved
    policy 进入显式无 active batch drain point，当前 Disabled 产品不产生 aux drain；
11. primary-only 映射保持 S1 readiness，aux outcome 不污染；
12. primary minimized 但 aux visible 时继续 render；all unavailable 时 paced idle；
13. 固定 shutdown trace 与 failure-injection tests；
14. Disabled 模式跑全部既有 single-window tests，证明无行为漂移。

完成门：用 fake supplemental path 即可在 Application tests 证明 two-window routing、one-submit
transaction、partial present 与 deterministic teardown，不需要 Editor UI。

### M1-D — Duct ImGui PlatformIO/renderer adapter

主要改动：

- `engine/ui/imgui_backend/imgui_context.h/.cpp`
- `engine/ui/imgui_backend/imgui_backend.h/.cpp`
- `engine/ui/imgui_backend/imgui_platform_input.h/.cpp`
- `engine/ui/imgui_backend/imgui_rhi_renderer.h/.cpp`
- 新增 viewport platform/renderer/retirement internal files
- `engine/ui/imgui_backend/CMakeLists.txt`
- imgui_backend unit/integration tests
- 仅为 source migration 修改 editor product backend composition，policy 固定 Disabled

按顺序：

1. 先写 Disabled/Required capability 与 flag ordering tests；
2. 合并 BackendPlatformUserData/IME state；
3. main viewport 建 borrowed records；
4. 实现全部 PlatformIO create/show/position/size/focus/title/alpha/DPI/IME callbacks；
5. 实现 renderer create/destroy/resize callbacks；
6. 建 sticky callback error mailbox 与 partial-create rollback；
   增加 bounded typed supplemental-fault queue/每帧 drain seam；
7. event 按 WindowId 路由，补 absolute mouse/hovered viewport/focus/IME；
8. EndFrame 后调用 `UpdatePlatformWindows`，不调用 default render/present；
9. finalized packet 收集主辅 draw data，aggregate upload，一次 recording；
   首次 target Presented 后才执行 latched aux Show/activation；
10. pipeline 按 target format 缓存；
11. target release ticket + Window retirement queue；
12. per-frame PollOnly service 与显式 queue-drain safe point；
13. `DestroyPlatformWindows` shutdown 与 device-lost tests；
14. 对照当前锁定版本官方 SDL3/Vulkan backend 的 callback/lifecycle checklist，记录有意差异。

完成门：fake Platform/RHI contract tests 可证明 callback 顺序、error、main borrow、aux ownership 和
retirement；Disabled 下当前 Editor UI 输出不变。

### M1-E — Engine-only detach/redock certification lab

新增 `labs/multi_window_lab/**`，只依赖 `engine/**` libraries，不 include `editor-app/**`。
lab 提供：

- `--backend vulkan|d3d12`；
- 一个 main dockspace；
- 三个无产品语义的 synthetic tool windows；
- target/window/viewport/GPU progress diagnostic overlay；
- failure injection：create target、resize、present、release；
- deterministic scripted scenario 与人工拖拽模式。

按顺序验证：

1. 将 synthetic Inspector 从 main dockspace 拖出，必须成为真实 OS window；
2. 再拖回主 dockspace，必须 redock 并 retire aux target/window；
3. 两个/四个 aux 同时显示；
4. resize 每个 aux，只改变其 target；
5. 关闭 aux，main/app 不退出；
6. 请求 main close，只走 primary close contract；
7. primary minimize、aux visible，aux 继续刷新；
8. all windows minimized，CPU 不 busy-spin；
9. 跨 100%/200% DPI monitor；
10. Unicode title/text、IME focus 在 aux 与 main 之间切换；
11. 连续 detach/redock 100 次，无 live handle/ticket/resource 增长；
12. Vulkan/D3D12 各跑完整矩阵；
13. X11 只在 capability/test 通过后标记；Wayland 显示明确 unavailable。

完成门：lab 证明用户描述的 detach/redock 交互和完整底层生命周期；当前 Editor panel/layout/chrome
零改动。

### 13.1 2026-07-22 工程收口证据

- **M1-C 已实现：** `ApplicationDesc` 在 Platform 创建前冻结 pointer routing，产品路径只捕获
  一个 UI-agnostic supplemental owner；process/primary/owned-aux event fail closed 分流，aux input
  不进 global Input。primary + live follower 在同一 device frame/command list/submission 中返回
  owner-local Inactive/Submitted facts；primary minimized 时仍可驱动 visible aux，全不可用时
  进入 bounded event wait。
- **M1-D 已实现：** `Required` 在 creation-time `CrossWindowDrag` 与 Platform/RHI capability
  完整时安装 PlatformIO/Renderer callbacks；main Window/target borrowed，aux owned；主辅 draw data
  aggregate upload/recording，aux 只在自己首次 typed Presented 后 Show；显式 presentation 状态机只让
  `AwaitingFirstPresent`/`Visible` 进入 request set，排除 `Hidden`/`Minimized`/`Retiring`。typed fault queue、sticky fatal、
  managed-window/fault budget、target ticket → Window retirement 与一次性内部故障注入均已闭合；
  25 个 viewport backend unit cases 进入 Windows CTest。当前 Editor/Project Manager 明确
  保持 `MultiViewportPolicy::Disabled`。
- **M1-E 已实现：** `labs/multi_window_lab` 只依赖 engine libraries，提供 Vulkan/D3D12、
  manual/scripted mode、3 个 synthetic tools、diagnostics 和 create/resize/present/release 故障注入。
  Dear ImGui scripted docking 被 `IMGUI_VERSION_NUM == 19280` 精确版本门 fail closed。
  Vulkan 与 D3D12 各 100 次 detach/redock 都自行 exit 0，最终均为
  `resources=5, auxWindows=0, auxTargets=0, retirementTickets=0`。D3D12 shared-present-queue
  fallback 只由 Application 在 render transaction 成功返回终态后的正式 lifecycle safe point 授权；
  lab 只消费该 supplemental contract，不把 drain 藏入 `Tick()`、callback 或 destructor。
- **统一自动验证：** Windows `debug-msvc-vcpkg-ninja` + `DUCT_BUILD_LABS=ON` 重新配置/
  全构建通过；匹配 build tree 的 `debug-msvc-ninja-no-benchmark` 为 2918/2918 通过，
  1 个自身前置不满足的 D3D12 case Skipped。include/build-graph/error/UI/startup-asset 静态门
  全绿，Python tools 175/175、ArchMap 9/9。WSL GCC 13.3.0 与 Clang 18.1.3 各自
  主测试 2699/2699 + integration 26/26，总流程 exit 0。
- **仍待人工裁决：** 双 backend 可见 detach/redock/close/minimize、100%↔200% mixed-DPI、
  IME candidate 跟随、1/2/4-window 主观 pacing、故障 UX 与黑/白空窗视觉 oracle。完整步骤只以
  `docs/engineering/editor-startup-multi-window-manual-test-runbook.md` 为验收入口。lab 自动通过
  不等于 Editor 产品已启用 multi-viewports。

## 14. 测试矩阵

### 14.1 Platform unit/contract

- default/valid/stale `WindowId`；
- registry slot generation increment；
- Window move 保持 ID，moved-from 不可操作；
- parent self/cycle/stale/cross-registry 拒绝，child 在 parent retirement 前先 reparent/retire；
- duplicate SDL ID/live registration 拒绝；
- creation timestamp 之前的 stale SDL event 不命中新 generation；
- aux close 不设置 `ShouldQuit`；
- Quit 才设置 process quit；
- primary/aux targeted resize/focus/input IDs 正确；
- destroyed-window late event bounded discard；
- WindowMoved、pointer enter/leave、minimized/restored target 正确；
- 1/2/4 window resize/mouse storm 的 coalescing 保序且 budget 有界；
- unknown live owner 不广播；
- logical/desktop/framebuffer coordinate fixtures，含负坐标；
- 100%/150%/200% DPI 与 display hotplug snapshot；
- Window property failure 保留 SDL error；
- SingleWindowDefault 不改变既有 SDL pointer policy；CrossWindowDrag 的 capture 在 mouse-up/focus-loss/
  failure/shutdown 都释放；
- 非 foreground WindowId 请求 capture 返回 Err；capture 只在 button-down/drag 小区间存在；
- CrossWindowDrag + ImGui Disabled + only-primary 的 click/drag/release 回归，证明 creation-time policy
  不会在 viewport enable 前破坏主窗口输入；
- WaitForEvents 的 EventAvailable/TimedOut、main-thread/reentrancy validation；wait 不移除 event，随后
  PollEvents 仍恰好收到一次 close/resize；
- Platform/Window thread-affinity failure；
- surface intent 只在 Vulkan window 设置 Vulkan property。

### 14.2 RHI pure contract

- invalid/stale/duplicate target request；
- normal-running request 缺 primary、additional PrimaryFramePacer、followers live 时 release primary 均拒绝；
- all unavailable -> Inactive 且无 active RHI frame；
- primary unavailable + aux acquired -> Active；
- target-local acquire failure + sibling acquired -> Active + failed entry，不伪造 rollback；
- follower NotReady/Timeout -> typed unavailable，siblings 继续，且无 N 倍 acquire wait；
- target info 的 WindowId 绑定、duplicate live Window target 创建失败；
- Active batch exactly-once Submit/Abort；
- explicit attachment 不在 acquired set 时失败；
- target format/extent 不从 primary 复制；
- one submitted batch 的 target outcomes 完整、无重复、无遗漏；
- Presented extent 非零且与该 target 本次 acquire 绑定；
- target-local failure 不改变其他 target outcome；
- outer Err 与 submitted/untrackable 严格区分；
- release 后 handle 立即 stale；
- ticket 在 last-use progress 前不完成，完成后 Window 才可 destroy；
- PollOnly 不阻塞；需要 shared queue drain 时返回 DrainRequired，只有显式 AllowPresentQueueDrain safe
  point 才可执行，未授权时 ticket/Window 保持有效；
- target resize 只修改对应 registry record；
- device frame slot 与 target image index 解耦。

### 14.3 Native classifier

Vulkan：

- acquire success/suboptimal/out-of-date/surface-lost/device-lost；
- acquire not-ready/timeout 的 follower policy；
- present overall result 与 `pResults[i]` 组合；
- 一项 out-of-date、另一项 success；
- resize/recreate 不影响 sibling target；
- surface/swapchain destruction order。

D3D12：

- `S_OK`、occluded、still-drawing、unknown success、failed/device-removed；
- per-target back-buffer-index refresh policy；
- sibling ResizeBuffers 独立；
- one Execute/Signal + N Present；
- one HWND one flip-model swapchain invariant。

### 14.4 Application

- primary vs aux close route；
- aux key/mouse/text 不进入 global Input；
- primary focus lost 清除 down/modifier state并产生 release，aux key-up 不会留下 stuck state；
- primary未消费 input 仍进入 Input；
- primary resize coordinator 忽略 aux；
- live unowned aux event fail-closed；
- collect 返回重复/stale target 时 frame fail；
- collect 返回 primary/non-Follower，或 target WindowId 不归该 owner 时 frame fail；
- no target acquired 的 lifecycle/UI正常无提交 cleanup；
- primary unavailable + aux acquired 仍 record/submit aux；
- Inactive/Submitted 两种完整 frame report 都传给 supplemental owner，begin unavailable/failed 不丢失；
- Submitted report 有 one common progress/target outcomes，且只包含该 owner 收集的 target；
- aux present failure 不构造 primary NotPresented；
- primary Presented extent 映射 S1 completion；
- post-submit callback failure 仍完成 tracking/retirement；
- primary minimized/aux visible 不 skip；
- all unavailable paced wait；
- shutdown trace 严格按 target -> Window -> Platform；
- Disabled/no supplemental owner 的原单窗口路径回归。

### 14.5 ImGui adapter

- Disabled 不安装 flags/callbacks、不创建 aux；
- Required capability 缺失返回 Err，不 silent fallback；
- Required 在非 `CrossWindowDrag` Platform 上失败；lab/future product 只能在 Platform creation 时选择该
  policy，ImGui backend 不运行时篡改全局 hints；
- platform callbacks 完成后才 advertise PlatformHasViewports；
- parent create/update/stale mapping 正确，闭环完成后才 advertise HasParentViewport；
- renderer callbacks 完成后才 advertise RendererHasViewports；
- main viewport borrow 从不被 destroy/release；
- aux create two-phase rollback；
- aux Show callback 只 latch；NotPresented 保持 hidden，首次 Presented 才 native Show，pre-present
  redock/close 从未可见；
- callback first-error-wins + related cleanup error；
- callback fault 只有 rollbackComplete 才能成为 typed recovered auxiliary fault；否则 fatal；
- recovered aux fault 不设置 Platform quit、不 silent disable，lab policy 关闭该 aux 后 main 继续；
- typed supplemental-fault DTO 保留 stage/root Error、每帧 drain；队列 overflow fail closed，runtime IDs 不
  进入 persistence；
- getter failure 使用 last-known 并 latch error；
- close/move/resize 设置正确 `PlatformRequest*`；
- NoInputs 只切 pointer passthrough，恢复时回 Normal；keyboard/text-input owner 不被该 flag 篡改；
- absolute mouse + hovered viewport；
- main/aux focus、cursor、text input、IME 切换；
- monitor/DPI/framebuffer-scale 更新；
- aggregate vertex/index upload 不覆盖；
- mixed target formats 选择不同 pipeline；
- unavailable aux 不进入 FrameGraph presentation pass；
- finalized token 恰好消费一次；
- texture retirement 等待 common progress；
- redock renderer-destroy 先于 platform-destroy；
- `DestroyPlatformWindows` 清全部 records/callbacks/flags；
- device-lost terminal drain 无悬挂 ticket。

### 14.6 GPU/window integration matrix

Windows required：

| Backend | 1 target | 2 targets | 4 targets | aux resize | aux close/redock | primary minimized + aux visible | retirement |
|---|---|---|---|---|---|---|---|
| Vulkan | required | required | required | required | required | required | required |
| D3D12 | required | required | required | required | required | required | required |

Linux：

| Window system | Platform registry | Vulkan multi-target | ImGui detach/redock |
|---|---|---|---|
| X11 | required before opt-in | required before opt-in | capability/test gated |
| Wayland | ordinary multi-window可单独存在 | 可单独验证 | explicit unavailable |

默认 unit CTest 不强塞真实 GPU/window；GPU tests 用既有 opt-in integration label/fixture。CI 没有相应
runner 时必须记录“未验证”，不能把 mock 绿灯写成 backend certification。

### 14.7 性能与 soak

M1-0 先建立机器 baseline，再把阈值写回测试配置，禁止本规格凭空编数字。至少记录：

- one editor frame 的 graphics submission count（必须恰好 1）；
- 1/2/4 windows CPU frame-time distribution；
- 每个 Present duration 与 actual mode；
- GPU frame progress；
- aux minimized/occluded 后 CPU 占用；
- 100/1000 次 detach-redock 的 live Window/target/ticket/descriptor 数；
- shutdown latency；
- Vulkan validation 与 D3D12 debug-layer output。

100 次 scripted detach/redock 后 live resource 数必须回到与初始状态相同；1000 次 soak 用于发现
generation wrap/queue growth/driver timing 问题，不替代 deterministic unit contract。

## 15. 手工验收 gate

每项只有二元结果：

1. **Detach：** 把 lab 的 `Synthetic Inspector` tab 拖出主 dockspace。通过条件：首次可见像素就是已
   Presented 的 panel 内容，无黑/白空窗 flash；随后成为可在任务切换器/桌面独立移动且持续刷新的真实
   OS window。
2. **Redock：** 把该窗口拖回 main dockspace 的 docking preview。通过条件：panel 合并，aux OS window
   消失，target ticket 最终 retired。
3. **Aux close：** 点击 aux 标题栏关闭。通过条件：aux 关闭，main process 继续；`ShouldQuit == false`。
4. **Primary close：** 点击 main 关闭。通过条件：只进入 primary close workflow，不由 aux adapter
   直接销毁 Application。
5. **Independent resize：** 拉伸 aux。通过条件：只有 aux extent/generation 改变，main swapchain 不动。
6. **Primary minimized：** 保持 aux visible 后最小化 main。通过条件：aux 继续响应/刷新。
7. **All minimized：** 最小化全部窗口。通过条件：CPU 不 busy-spin，恢复任一窗口后继续。
8. **Mixed DPI：** aux 从 100% monitor 拖到 200% monitor。通过条件：窗口/鼠标/裁剪/渲染 extent 对齐；
   本批次不以当前字体视觉 polish 作为通过声明。
9. **IME：** main 与 aux 的文本框交替输入中文。通过条件：candidate window 跟随当前 viewport，旧窗口
   text input 停止。
10. **Backend parity：** 同一动作分别用 Vulkan/D3D12。通过条件：两者行为一致，日志显示一个 device、
    一个 submission timeline、多个 targets。
11. **Failure injection：** aux target create/present 各失败一次。通过条件：partial/failed aux 先安全
    retire，lab 显示 typed fault，main 不误退出、不吞 Error；release/retirement proof 失败则必须进入
    FatalBackendFault，且 Window 仍不得提前销毁。
12. **Loading isolation：** 运行 S1 startup。通过条件：小型 Loading 从未登记成 SDL WindowId/ImGui
    viewport/RHI target，且在 primary Ready 前没有 aux viewport。

## 16. 验证命令

依赖 manifest 变化时：

```powershell
.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows
```

默认 Windows：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja -DDUCT_BUILD_LABS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
```

定向 tests 的最终名称以实施时 CMake 登记为准，至少覆盖：

```powershell
ctest --preset debug --output-on-failure -R "duct_test_(platform|platform_sdl3|rhi_presentation|application|imgui_backend)"
```

fallback 严格按仓库规则，只在 MSVC+Ninja 实际失败/停滞后使用 clang-cl+Ninja；不得改用其他生成器。

Linux portability：

```powershell
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

architecture/include/docs：

```powershell
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
python -m pytest tools/archmap/tests tools/tests tools/build_test/tests -q
git diff --check
```

若 `archmap` console script 不存在，按仓库规则改用 `python -m archmap.cli`。真实 GPU/lab 命令在
M1-0/M1-E target 落地时写入对应 README，不在 API 尚未存在时编造 executable 名。

## 17. 停手条件

遇到任一项，停止对应实施单元并报告：

1. M1-0 证明 Vulkan 或 D3D12 多 target 必然产生近似 N 倍 refresh stall，且尚无明确 follower pacing
   contract；
2. 只能为每个 aux 创建第二个 RHIDevice/Application；
3. 需要让 ImGui backend include SDL/Vulkan/DXGI private headers；
4. 只能用官方 backend 旁路 Duct owner；
5. 无法把 WindowClose/resize/input 精确 target 到 typed WindowId；
6. 关闭 aux 仍必须设置 global quit；
7. normal aux close 只能用 device-wide WaitIdle 才能保证 lifetime，且 M1-0 也无法证明可接受的
   per-present completion/present-queue drain policy；
8. 无 per-present completion 时，RHI 既不暴露显式 DrainRequired/service safe point，又准备让 ticket
   永久 pending 或在 destructor/callback 中隐式阻塞；
9. target/window shutdown order无法由 GPU + WSI completion ticket 证明；
10. 一次 UI frame 必须用多个独立 frame slots/submission serial 才能绘制；
11. RHI v3 只能保留 implicit primary swapchain 才能让旧代码 build；
12. S1-C 与 M1-B 在完成 private scaffolding 后仍无法形成一次 buildable public cutover，或只能靠 v2/v3
    双 public protocol、compat wrapper/alias 才能闭合；
13. primary readiness 只能从任意 aux Present 或 outer Result Ok 猜测；
14. Wayland capability 不足却准备 silent enable；
15. 需要修改当前 Editor panel、dock layout、toolbar、custom chrome 或 Project Manager 才能继续；
16. 需要持久化 WindowId/SDL ID/ImGuiViewportID/RHI handle；
17. mixed-DPI policy 无法从 repo/upstream 证据决定，且两个方向会形成不同 future UI contract；
18. 目标文件有无法辨认的重叠用户改动；
19. GPU integration 没跑却准备声称 Vulkan/D3D12 certified。

## 18. 实施完成时的文档更新

- `docs/architecture/01-core/01-platform.md`：把 planned manager 改为真实 registry/identity/capability/
  event/close/lifetime contract，删除 raw BroadcastEvent；
- `docs/architecture/01-core/03a-rendering-rhi.md`：RHI v3 target/batch/outcome/pacing/retirement；
- `docs/architecture/01-core/03h-frame-resources-sync.md`：one batch common progress 与 target image
  tracking；
- `docs/architecture/05-infrastructure/12-application.md`：primary/supplemental event/frame/shutdown；
- `docs/architecture/04-editor/imgui-backend.md`：PlatformIO/Renderer callbacks、error mailbox、DPI/IME、
  aggregate rendering；
- `docs/architecture/04-editor/dgui.md`：只登记可消费 multi-viewport backend，不更改视觉/layout；
- `docs/architecture/05-infrastructure/editor-app.md`：当前 product policy 仍 Disabled，future UI opt-in seam；
- `docs/architecture/CODEBASE_REALITY.md`：只在各批实际落地后登记，不提前宣称 Editor multi-window 已启用；
- `docs/engineering/ui-vendor-matrix.md`：更新 ImGui 版本实测能力/平台限制；
- lab README：backend、manual gate、known platform limitations、性能证据。

front-matter/target 变化后按 archmap 规则更新生成物；不能只改 prose。

## 19. 完成定义

M1 只有同时满足以下条件才完成：

1. Platform 有 generation-checked `WindowId` 与 live registry，SDL ID 不泄漏；
2. Quit、primary close、aux close 三种语义分离；
3. primary/aux resize/input/focus 全部 targeted，aux input 不进 global Input；
4. Window/display/absolute-coordinate/DPI/capability contract 真实且有测试；
5. 一个 RHIDevice 支持 N explicit presentation targets；
6. 每个 target 可验证绑定唯一 live WindowId，primary context 同时验证 Window/target identity；
7. 一帧一个 device frame slot、一个 graphics submission、一个 common progress；
8. 每个 target 有独立 acquire/present outcome、format、extent、resize/recreate；Inactive/Submitted
   report 都能把完整事实交给 owner；
9. Vulkan/D3D12 都完成 multi-target backend，不是单 backend 演示；
10. target release 与 Window destruction 由 GPU + WSI completion retirement ticket 闭合，normal close
    无隐藏的 device-wide wait-idle；PollOnly/explicit queue-drain service 能保证 fallback ticket 不会永久
    pending，无法证明成本的设备显式 unavailable；
11. S1 primary-only readiness 与 M1 multi-target 共用 RHI v3，不存在中间 v3/v4 二次推翻；
12. Application 正确路由 supplemental owner，并支持 primary minimized + aux visible；
13. ImGui Required policy完整实现 PlatformIO/renderer callbacks，且只在 creation-time CrossWindowDrag
    Platform 上启用；Disabled 保持当前产品行为；
14. callback void failure 通过 sticky mailbox fail closed，partial create/shutdown 可证明；
    可完整 rollback 的 aux fault 与 backend-fatal fault 强类型区分，二者都不被 silent fallback；
15. absolute mouse、hovered viewport、focus、cursor、IME、monitor/DPI 按具体 viewport 工作；
16. ImGui draw data aggregate recording，pipeline 按 target format，UI资源等待 common progress退休；
    aux native Show 只发生在该 target 首次 Presented 后，detach 无空 backbuffer flash；
17. engine-only lab 在 Windows Vulkan/D3D12 都能 detach/redock/close/resize/跨 monitor；
18. 1/2/4 window pacing 证据不存在近似 N 倍 refresh stall，长期循环无资源增长；
19. X11/Wayland capability 声明诚实，未验证平台不冒充 supported；
20. Loading 仍是小型独立 startup presentation，不属于 SDL/ImGui/RHI multi-window；
21. 当前 Editor UI、Project Manager、custom chrome、Workbench layout 未被设计或改造；
22. build/unit/integration/manual/validation evidence 完整，未运行项有精确说明；
23. architecture docs、ArchMap 与 CODEBASE_REALITY 只反映真实落地状态；
24. S1-C/M1-B 严格按 private scaffolding -> one buildable public cutover -> closure/certification
    完成 RHI v3 迁移；旧 public frame symbols 全仓归零，不存在 v2 shim、双 dispatch 或双 public protocol；
25. `docs/reference/multi-window-presentation-probe-baseline.md` 具备机器/驱动/capability fingerprint、
    原始 artifact provenance 与可复跑命令，并把 capability、pacing、retirement 和 fallback 结论限定在
    已验证环境内。
