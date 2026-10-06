---
id: platform
layer: 1
title: Platform
status: v0
path: engine/platform/
group: core
cmake_targets: [duct_platform]
depends_on: [core]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L0: Platform Layer (SDL3)

## 职责

屏蔽 Windows/Linux 操作系统差异，向上层提供统一的窗口、输入、事件、计时、显示管理、剪贴板等接口。**不包含任何渲染逻辑**——Vulkan surface 创建所需的 OS 窗口句柄由本层透传。

Platform 层是引擎最低层，所有其他模块通过它访问 OS 能力。它作为可替换的抽象层设计——当前实现基于 SDL3，未来可切换到其他后端。

## 依赖

- `01-core/error-policy.md` — `Result<T>` 返回类型、`DUCT_ASSERT`/`DUCT_VERIFY` 宏、错误处理合约
- 外部依赖：SDL3

---

## 核心设计原则

| 原则 | 说明 |
|------|------|
| **零渲染逻辑** | 不创建 Vulkan Instance/Device/Swapchain，只透传 native handle |
| **平台无关接口** | 上层代码不 `#include <SDL3/SDL.h>`，全部通过 `duct::platform` 命名空间 |
| **线程安全边界** | Window/Platform event API 仅 Platform owner thread；内部 queue 同线程转换、合并、Drain |
| **可替换后端** | public value/PIMPL contract 不泄漏 SDL identity；SDL3 是 backend 实现细节 |
| **显式生命周期** | `Platform::Create()` 与每个 `CreateWindow()` 分别返回 `Result`；窗口由 move-only lease 持有 |

---

## 模块划分

### 1. Window Manager

负责窗口的完整生命周期管理，从创建到销毁，包括显示模式切换、DPI 感知、多窗口支持。

#### 窗口创建

```
WindowDesc:
  title: const char*         // 窗口标题；不得为 null
  width: uint32              // 初始宽度（逻辑像素）
  height: uint32             // 初始高度（逻辑像素）
  vsync: VsyncMode = Mailbox
  resizable: bool = true
  highDPI: bool = true       // 启用 High-DPI 模式
  surfaceIntent: WindowSurfaceIntent = VulkanSurface
                            // Vulkan 创建 surface 能力；或仅要求 native handle
  transparentFramebuffer: bool = false
                            // framebuffer alpha 参与桌面逐像素合成；创建后保持不变
  chromeMode: WindowChromeMode = NativeDecorated
  sizeConstraints: WindowSizeConstraints
  initialVisibility: WindowInitialVisibility = Visible
  taskbarMode: WindowTaskbarMode = Normal
  pointerInputMode: WindowPointerInputMode = Normal
                            // Passthrough 只影响 native pointer hit-test
  parent: optional<WindowId> // 同一 Platform 中的 non-owning typed relation
  initialPosition: optional<WindowLogicalPosition>
                            // virtual-desktop logical coordinates；负坐标合法
  focusable: bool = true
  alwaysOnTop: bool = false
```

`WindowSurfaceIntent::{NativeHandleOnly, VulkanSurface}` 是 Platform-owned 的窗口创建需求，
不引用也不复制 `rhi::Backend`。SDL3 backend 只在 `VulkanSurface` 时设置
`SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN`；`NativeHandleOnly` 不声明 Vulkan window capability，供
D3D12 等只消费 native handle 的上层路径使用。未知 intent 在创建 SDL window 前返回 `InvalidData`，
不得回退 Vulkan。默认值保持 `VulkanSurface`，因此既有调用方和旧配置行为不变。

`WindowInitialVisibility::Deferred` 在 native create property 阶段直接创建 hidden window，避免
RHI/swapchain/UI 尚未 ready 时窗口抢先曝光。`Window::Show()` / `Hide()` 是严格转换：已经 visible 的窗口
再次 Show、已经 hidden 的窗口再次 Hide 都返回 `InvalidState`。Platform lifetime 内独占
`SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN=0` 与 `SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED=1`，销毁时成对恢复
原值，因此 `Show(NoActivate)` 不主动请求激活，`Show(Activate)` 在成功显示后显式 raise 并请求激活。

`transparentFramebuffer` 要求 SDL 创建透明 framebuffer；未满足时显式失败。
`Window::HasTransparentFramebuffer()` 在 owner thread 校验 live lease 后返回 native 属性。
Windows 透明窗口关闭系统过渡动画，由 SDL 配置逐像素合成；
Platform 不创建交换链或 DirectComposition visual。
RHI 必须选择与窗口透明要求一致的 surface composite-alpha mode。
激活是 window-system request，不是跨平台焦点后置条件；尤其 X11 首次 map 是否聚焦由 window manager
决定，不能把 `SDL_WINDOW_INPUT_FOCUS` 的瞬时值当成 `NoActivate` 的成功判据。
non-focusable window 的 Activate 请求在显示前即失败，
不会留下半转换的 visible window。由于 SDL init/quit、event pump 与该 hint 都是 process-global，backend
只允许一个 live Platform owner；竞争创建返回 `AlreadyExists`，原 owner 销毁后才允许下一段 Platform
lifetime。

窗口位置使用 `WindowLogicalPosition` 表达虚拟桌面 logical coordinates，负坐标合法。`SetPosition` 是向
window system 发出的定位请求，可能被约束或拒绝；`GetPosition` 返回 window system 最后报告的位置，不承诺
与请求值精确相等。当前真实 capability 只对 Windows SDL backend 与 X11 开放；Wayland、dummy 或未知
backend 的 initial/Get/Set position 均返回显式 `InvalidData`，不得以 `(0,0)` 冒充成功。
`WindowTaskbarMode::Utility`、focusable、always-on-top 也在
native create property 阶段设置。title、opacity、always-on-top 的运行时变更全部保留 SDL failure；title
拒绝 embedded NUL，opacity 拒绝 NaN/Inf 和 `[0,1]` 外值。

`WindowDesc::parent` 与 `Window::SetParent()` 通过 Platform-owned registry 保存 non-owning typed
relation，并同时验证真实 `SDL_Window` parent。parent 必须属于当前 registry 且处于 Live；self-parent、
cycle、stale/retiring parent 与重复设置均显式返回 Err。SDL 明确禁止直接把窗口 reparent 到当前 sibling，
因此该情况也 fail-closed；调用方必须先 `SetParent(nullopt)`，再设置新 parent。关系变化不转移 Window
lease 或 presentation target ownership。

`Window::BeginRetirement()` 是不可回滚转换：registry 先移除 live event mapping 并建立 tombstone，再请求
OS hide。外层 `Result` 的 `Err` 只表示尚未进入 Retiring；`Ok(WindowRetirementBeginReport)` 明确证明
transition 已发生，OS hide 失败作为 report 内的 typed diagnostic 返回，调用方不得因此重试 transition。
Retiring lease 保留 typed ID 和 native resource lifetime，但除 `Id()` 与析构外的 Window 操作全部显式失败。
parent 有 Live child 时不得开始 retirement；child 已 reparent 或进入
Retiring 后才允许 parent retirement。正常 owner 必须按 child-before-parent 释放 lease；若误序析构，backend
会记录错误并先拆除 native child relation，拆除失败则把 parent native cleanup 延后到最终 SDL shutdown，
不得让 SDL 的递归 parent destruction 造成 child UAF。

`WindowSizeConstraints` 以逻辑像素声明最小尺寸和工作区可达策略。平台默认 `320 x 200`；
100% user scale 时 Project Manager 使用 `760 x 624`（包含 64px 标题栏），Workspace editor 使用
`960 x 680`；更高 user scale 的产品最小值由 editor-app policy 解析后通过同一 typed constraints API
提交。Platform 不解释用户偏好，只按当前窗口 DPI 把 logical constraints 转换为 native bounds。重复提交
完全相同的约束是幂等操作，不得重复触发 native frame recalculation 或非交互 resize transition。
Win32 custom chrome 在 `WM_GETMINMAXINFO` 按当前 DPI 换算约束，并在 `WM_EXITSIZEMOVE`、DPI 变化及显示器/
工作区变化后归一化到最近显示器工作区；跨屏拖拽过程中不钳制位置。

Win32 custom chrome 将 `WM_NCACTIVATE` 转发给 SDL 窗口过程，以保留原生前台切换的输入焦点同步；
转发时 `lParam = -1` 禁止原生标题栏绘制，不得为隐藏标题栏吞掉激活消息。

`WindowHitTestProvider::maximizeButtonPaintPolicy` 只声明 maximize button 的绘制 owner，不改变
命中语义。默认 `PlatformRendered` 保持既有窗口行为；Project Manager 使用 `ClientDrawn`，由 DGUI
绘制 maximize button，同时 Win32 仍将 `MaximizeButton` 映射为 `HTMAXBUTTON`，保留 Windows Snap Layout 和
非客户区辅助功能语义。该路径的 maximize/restore click 由 Win32 adapter 在
`WM_NCLBUTTONUP(HTMAXBUTTON)` 唯一消费，产品 DGUI 不再重复执行窗口动作。Win32 对
`ClientDrawn` maximize button 消费 `WM_NCMOUSEMOVE`、`WM_NCLBUTTONDOWN/UP` 和
`WM_NCMOUSELEAVE`，阻止原窗口过程叠加 native caption visual 或重复处理点击；窗口仍保持 DWM
non-client rendering，以保留 custom frame 的系统边框、阴影和圆角能力。
`SetHitTestProvider` / `ClearHitTestProvider` 只更新输入命中数据；DWM frame 配置由 chrome 初始化和
DPI 变化负责，不随产品提交命中区域重复应用。

Win32 和 SDL custom chrome 共用 platform-private `ResolveWindowHitTestRegion()`，显式 region 优先于
titlebar/resize fallback，产品层不直接判断 X11、Wayland 或 Win32 native hit-test。Linux 在创建窗口时即
设置 SDL borderless property，随后通过 `SDL_SetWindowHitTest()` 把 Caption/八向 resize 映射给当前 SDL
video backend；最大化状态下 resize region 降为普通 client region。该路径不直接依赖 X11/Wayland API，
实际 backend 名由 `WindowChromeCapabilities::videoDriver` 暴露用于诊断。

`platform::InitDesc::windowSystemPreference` 是产品入口在 `SDL_Init()` 前声明 video backend 偏好的
唯一合同。Linux Project Manager 使用 `PreferWayland`，映射为 SDL 的 `wayland,x11` 有序候选，
避免 WSLg 下 SDL 自动选择 XWayland 后出现 client geometry 与 input coordinate 偏移；Wayland 不可用时
仍允许 SDL 显式回退 X11。环境变量 `SDL_VIDEO_DRIVER` 保持更高优先级，供诊断和恢复使用。`Automatic`
会清除同进程前一段 Application lifetime 留下的普通优先级 hint，因此后续 Workspace Editor 不继承
Project Manager 的 backend policy。非 Linux 平台不得接受 Wayland 偏好。

`WindowChromeCapabilities::maximizeButtonActionOwner` 是窗口动作 exactly-once 合同：Win32 custom chrome
由 Platform 消费 `HTMAXBUTTON`，SDL Linux custom chrome 由 Client 调用统一 `Window::Maximize()` /
`Window::Restore()`。Linux generic maximize/restore 只提交 SDL 的异步 compositor 请求，不在主线程调用
`SDL_SyncWindow()` 等待动画完成；请求失败立即返回 `Err`，实际状态由后续 SDL window event 收敛。
绘制 owner 与动作 owner 是两个独立维度，不得根据平台宏在产品 surface 重复猜测。

平台事件包含不可消费、不可进入普通 `Input` 的
`WindowInteractiveResizeBegin/WindowInteractiveResizeEnd`。Win32 在首次 `WM_SIZING` 时产生 begin，
并在对应的 `WM_EXITSIZEMOVE` 时产生 end；单纯的 `WM_MOVING` 不进入 resize 状态。其它 SDL backend
通过 platform-private resize policy 把 resize extent 与当前 primary pointer button state 组合成交互边界：
只有左键仍按下的 resize event 可以产生 begin，`SDL_GetGlobalMouseState()` 观察到释放后产生 end。
Wayland 后端的该查询直接读取 seat button state，即使 hit-test 接管并吞掉普通 mouse button event 也保持
有效；quiet-period 只允许清除 startup/non-interactive suppression，禁止结束仍按住鼠标的真实拖拽。
startup configure、maximize/restore/minimize、fullscreen 和 display-scale transition 会进入
non-interactive suppression，不得伪装成交互拖边。产品发起的异步 maximize/restore/placement 在提交 SDL
请求前向同一 policy 声明 non-interactive transition，确保事件队列顺序确定。

`WindowChromeCapabilities::interactiveResizePresentationOwner` 是 resize presentation 的 exactly-once
合同：Win32 custom chrome 由 Platform native child overlay 呈现，SDL Linux custom chrome 由 Product UI
在正常帧中呈现；native decorated window 仍由 Platform/desktop 负责。两种 custom executor 共用
`kInteractiveResizeBackground`、`kInteractiveResizeLabelColor` 和 `kInteractiveResizeLabel`；Product UI
通过 theme `ResizePresentation` role 消费与 `kInteractiveResizeLabelLogicalSize` 相同的 16px 已烘焙
binding，产品层不得再按平台宏复制颜色、字号或文案，也不得重采样其他 font role。

Win32 API 失败在调用点立即捕获 `GetLastError()`，DWM/COM 失败保留原始 `HRESULT`；两者通过
Platform-local error factory 写入 `NativeErrorCode`，不得在后续清理调用之后重新读取或只拼进
字符串。该诊断契约不改变 custom chrome 的布局、命中测试、颜色或窗口行为。

**VsyncMode 枚举**：

| 模式 | 说明 | 适用场景 |
|------|------|----------|
| `VsyncMode::Off` | 不等待，画面可能撕裂 | 性能测试 |
| `VsyncMode::On` | 标准 V-Sync (FIFO) | 稳定 60fps 游戏 |
| `VsyncMode::Mailbox` | 三重缓冲，最低延迟 | 推荐默认 |
| `VsyncMode::Adaptive` | 掉帧时关闭 vsync | 帧率波动容忍 |

#### SDL3 窗口属性映射

SDL3 使用 Properties API 替代旧版 flag 系统，所有窗口属性通过 `SDL_PropertiesID` 管理：

| Platform 概念 | SDL3 API | 说明 |
|--------------|----------|------|
| 窗口句柄 | `SDL_Window` | 通过 `SDL_CreateWindowWithProperties()` 创建 |
| 窗口属性 | `SDL_PropertiesID` | `SDL_GetWindowProperties()` 获取 |
| 显示模式 | `SDL_DisplayMode` | 包含 pixelW/H、refreshRate、pixelDensity |
| 显示 ID | `SDL_DisplayID` | 多显示器枚举 |
| Window pixel density | `SDL_GetWindowPixelDensity()` | framebuffer pixel 与 window logical coordinate 的单次查询比例 |
| Content/display scale | `SDL_GetWindowDisplayScale()` | pixel density 与显示内容缩放的组合 |
| 窗口标志 | `SDL_WINDOW_HIGH_PIXEL_DENSITY` 等 | Properties 中设置 |
| 全屏切换 | `SDL_SetWindowFullscreen()` | true=桌面模式, false=窗口 |
| Client chrome hit-test | `SDL_SetWindowHitTest()` | Linux X11/Wayland 由当前 SDL video backend 执行拖拽/resize |
| 当前 video backend | `SDL_GetCurrentVideoDriver()` | 只用于 capability/diagnostic，不作为产品行为分支 |
| Native Handle | `SDL_GetPointerProperty(SDL_PROP_WINDOW_WIN32_HWND_POINTER)` | Windows: HWND |
| Native Handle | `SDL_GetPointerProperty(SDL_PROP_WINDOW_X11_WINDOW_NUMBER)` | Linux: X11 Window |
| Native Handle | `SDL_GetPointerProperty(SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER)` | Linux: Wayland |

**注意**：不同平台/后端的 native handle 属性名不同，需用 `#ifdef` 按平台取。

#### 窗口生命周期

```
状态机:
  [Created] → [Shown] → [Active]
       ↓         ↓         ↓
  [Hidden] ← → [Minimized] ↔ [Maximized] ↔ [Fullscreen]
       ↓         ↓         ↓         ↓
  [Resizing] [Moving] [FocusGained/Lost] [DPIChanged]
       ↓
  [Closing] → [Destroyed]
```

并非每个理论状态都已经拥有 public event。当前 `EventType` 明确提供 close、logical/framebuffer resize、
interactive-resize begin/end、focus、move、pointer enter/leave、minimized/restored 与 display-scale facts；
上层只能顺序读取 `Platform::GetEvents()`，不存在 Platform raw-event subscription/broadcast API。

#### Display 快照与多窗口能力

M1-A 的真实 public contract 位于 `display.h`。`DisplayId` 是显示器连接期间有效的 process-local
identity，不是可持久化资产 ID；`DesktopLogicalRect` 的 origin 使用虚拟桌面 logical coordinates，允许
负坐标，已验证快照的 width/height 必须为正。

`Platform::GetDisplays() -> Result<vector<DisplaySnapshot>>` 每次调用都重新查询 SDL，并返回完全 owned 的
`id/bounds/usableBounds/dpiScale/primary` value snapshot；SDL array/pointer 不越过 backend 边界。调用方在
display hotplug/topology event 后重新调用即可得到新拓扑，不缓存 SDL 指针。查询要求 Platform owner thread；
未初始化、跨线程、空拓扑、无 primary、重复/无效 ID、非正 extent、NaN/Inf/非正 DPI 或任一 SDL 查询失败
都返回显式 Error。snapshot 保证恰好一个 primary，100%/150%/200% fractional scale 与负坐标有纯 fixture
覆盖，真实 SDL 查询也验证 owned refresh。

`Platform::GetMultiWindowCapabilities() -> Result<MultiWindowCapabilities>` 返回当前 Duct public path 已闭合
的能力，而不是 SDL/native 理论上可能支持的能力。false 是 fail-closed 合同。Windows 当前十项能力全真；
X11 在真实 capability probe 前只声明 top-level、absolute position、per-window DPI、utility 与 parent，pointer
五项（global position、hovered identity、capture、relative mode、passthrough）保持 false；Wayland 只声明
top-level、per-window DPI 与 parent，明确不声明 absolute/global position、hovered identity、capture、relative
mode、passthrough 或 utility。未知 backend 全部 false。
capability 表示 backend operation 已闭合，不代表当前 Platform lifetime 已选择 `CrossWindowDrag`，也不能被
误用为“Required multi-viewports 已 ready”。

#### Pointer routing、capture 与 passthrough

`platform::InitDesc::pointerRouting` 是 immutable creation-time policy，默认
`PointerRoutingPolicy::SingleWindowDefault`。默认策略在 live Platform lifetime 内不改变
`SDL_HINT_MOUSE_AUTO_CAPTURE` 或 `SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH`；backend 仍会在 SDL shutdown 后恢复进入
Platform 前的精确 hint 状态，抵消 `SDL_Quit()` 自身对全局 hint 的重置。`CrossWindowDrag` 在 SDL init 前把
auto-capture 设为 false、focus click-through 设为 true，销毁后同样恢复原值。若有效值被更高优先级 override
阻止，Platform 创建显式失败，不能伪装 policy 已生效。`GetPointerRoutingPolicy()` 返回 immutable active
policy，供后续 ImGui adapter 在 advertise viewport flags 前验证；adapter 不拥有也不修改这些 SDL global hints。

`Platform::GetGlobalPointerPosition()` 返回浮点 `DesktopLogicalPosition`，坐标属于 virtual-desktop logical
space，负值和 fractional 值合法；非有限值返回 Error。Windows 的
`Platform::GetPointerFocusWindowId()` 从 desktop pointer 位置执行 Win32 top-level hit-test，跳过 Duct
`HTTRANSPARENT` window 后反向解析成当前 registry 的 live generational `WindowId`；因此即使另一窗口持有
capture，结果仍表达物理 hover，而不是被 capture 固定的 `SDL_GetMouseFocus()`。无 hovered Duct window 是
`Ok(nullopt)`，解析到不一致的 Duct owner 是 invariant error。两项查询都要求 Platform owner thread，并由
capability fail-closed；X11/Wayland 在真实 probe/实现闭环前不冒充支持。

mouse motion、button 与 wheel event 共享 `PointerEventPositionData`：`local` 属于 target window client
area 的 logical space，`desktop` 属于 virtual-desktop logical space，二者分别由 `hasLocal` / `hasDesktop`
声明有效性，`(0, 0)` 与负值都不能作为缺失哨兵。SDL pointer event 自带的 local position 总是保留；只有
backend 同时闭合 absolute-window-position 与 global-mouse-position capability 时，Platform 才按 SDL event
顺序维护每个 window 的 desktop origin，并以 `origin + event-local` 推导同一事件的 desktop position。禁止在
转换 queued event 时调用异步 global-pointer query 冒充 event-time position。当前 Windows 产生两域坐标；
X11/Wayland 在 global position capability 闭合前只产生 local。旧回放/自定义 producer 可让任一 validity 保持
false；`Input` 与当前单窗口 ImGui input adapter 只消费 local。

`Platform::SetPointerCapture(Some(id))` 只在 active backend 支持 capture 且 Platform 创建时选择
`CrossWindowDrag` 时可用。ID 必须 live、同时对应当前物理 hover window 与 `SDL_GetMouseFocus()` window，且至少
一个 mouse button 真实处于 down 状态；只有全部 captured buttons release 前的短 drag burst 可以持有
process-global capture。SDL 还要求 keyboard focus 非空；在 capture 前或 native 调用失败后确认
keyboard focus 已消失，或物理 hover / SDL mouse focus 已变化，均返回非致命
`DeferredFocusChanged`，调用方只能从新快照重试，不得把正常的窗口切换升级成 Platform 失败。
controller 记录 typed owner 与 native window，并在最后一个 button-up、window focus loss、event-pipeline fault、
Window retirement/destruction 和 Platform shutdown 释放。native release 失败不会清除仍活跃的逻辑 owner，
也不会允许另一窗口夺取 capture；错误显式返回，native window cleanup 延后到 SDL shutdown 以避免悬空指针。

`Window::SetRelativePointerMode(WindowRelativePointerMode::{Absolute, Relative})` 是与上面的短时 capture
互相独立的 per-window gesture facility，不要求 `CrossWindowDrag`。`Relative` 隐藏光标、把光标约束在窗口内，
并在窗口与桌面边缘继续产生 motion，因此编辑器可以按住右键甩视角而不在边缘停住。相对模式生效期间 SDL 仍会
填充的绝对 x/y 描述的是约束本身而非用户意图，`sdl3_event_converter.cpp` 的唯一打点处因此把 `hasLocal` /
`hasDesktop` 置 false，只保留 `dx` / `dy`；`Input` 与 ImGui input adapter 的既有 validity 守卫使光标在相对
模式期间原地冻结。同一时刻只有一个 live window 能持有相对模式，`Platform` 在 focus loss、Window
retirement/destruction、process `Quit`、event-pipeline fault 与 shutdown 上强制释放，异常退出不会留下永久
隐藏的光标。SDL 不会自行恢复进入相对模式前的光标位置，controller 因此在 `Begin()` 快照 window-local 位置
并在关闭前 warp 回去。能力位是 `MultiWindowCapabilities::relativePointerMode`：Windows 为 true，
X11/Wayland 在真实 probe 前保持 fail-closed，不支持时返回显式 unsupported error 而不是伪装成功。
若析构时 native release 失败且 relative controller 仍保留该 Window owner，Window 不得销毁 controller
借用的 `SDL_Window*`；native cleanup 与 pointer capture 使用同一安全判定，延后到 Platform 的 SDL shutdown。

`WindowDesc::pointerInputMode` 与 `Window::SetPointerInputMode()` 只控制 pointer hit-test，不改变 keyboard/IME
owner。当前只有 Win32 闭合 `Passthrough`：Duct 的 per-window subclass 在 native-decorated 与 custom-chrome
两种模式下都对 `WM_NCHITTEST` 返回 `HTTRANSPARENT`，恢复 `Normal` 后若 custom chrome 不再需要 subclass，
立即还原原 WndProc/property。X11、Wayland 与未知 backend 显式返回 unsupported error，能力位保持 false。

#### 多窗口支持

M1-A 已落地第一段真实基础：`Platform::Impl` 是 backend-private SDL window registry 的唯一 owner，
`Window` 是携带 typed `WindowId {index, generation}` 的 move-only lease。成功创建后 native pointer、
`SDL_WindowID` 与 typed ID 同时登记；move 不改变 typed ID；销毁递增 generation，stale ID 不会命中新
窗口。registry 用 event timestamp 与至少保留到下一次成功 `PollEvents()` 的 tombstone 拒绝 SDL ID
复用后的迟到事件。process-level per-slot generation domain 跨顺序 Platform lifetime 保留下一代值，
因此旧 Platform 的 bare `WindowId` 也不会别名到 successor Platform 的窗口。`SDL_WindowID` 不越过
backend 边界。

`Platform::PollEvents()` 是唯一 SDL event pump。现有 close、resize、framebuffer resize、focus、key、
mouse、wheel、text 与 display-scale event 先经 registry 解析，再携有效 `WindowId` 进入 public
`Event`；unknown/stale/retired native target 只做有界诊断并丢弃。process `Quit` 的 typed ID 无效，且
只有 process `Quit` 设置 `Platform::ShouldQuit()`；`WindowClose` 只产生 targeted event，由上层 owner
决定 primary/auxiliary close policy。SDL 明确允许 key down/up 与 mouse motion/button/wheel 的 `windowID`
在没有对应 keyboard/mouse focus 时为零；这类 unowned input 没有合法 Duct target，Platform 直接丢弃且不把正常的无焦点
输入升级为 poll failure。其它 targeted event 的零 ID 仍返回包含 SDL event type 的显式错误。

多窗口 lifecycle facts 同样经过 registry：`WindowMoved` 携 virtual-desktop logical position（负值合法），
`WindowPointerEnter` / `WindowPointerLeave`、`WindowMinimized` / `WindowRestored` 携 typed target。它们从
SDL window event 一次转换进入同一 ordered event stream，不通过每帧 window-flag 猜测替代。

每次 `Platform::PollEvents()` 开始时清空上一 epoch 的内部 queue；`platform::InitDesc::eventQueueCapacity`
提供正数 fixed budget，默认 256，创建时一次分配，帧内不增长。`EventQueue::kCoalescibleTypeCount` 是每个
有效 `WindowId` 在同一 epoch 最多保留的可合并类型数（Moved / logical resize / framebuffer resize /
display-scale / MouseMove）。紧 budget 必须按「窗口数 × 该常量 + 不可合并事件」预留，不能假设 queue 里
只有测试注入的那一类事件。queue 只对有效且相同 `WindowId` 的
`WindowMoved`、logical/framebuffer resize、display-scale 与 `MouseMove` 做合并：新 payload 保留最后
absolute fact，mouse motion 仅在旧、新和相加后的 relative delta 都为 finite 时累加。合并项被移动到其
最后一次出现的位置，因此交错窗口仍按最后 occurrence 保序。close、interactive-resize begin/end、focus、
key、button、wheel、text、pointer enter/leave、minimize/restore 和 process Quit 都是 hard ordering barrier，
禁止跨越。无法安全合并且 budget 已满时，`PollEvents()` 返回显式 Error，消息包含 event type、typed window
index/generation、当前 count 与 capacity；不得静默丢弃或改用无界容器。

`Platform::WaitForEvents(timeout)` 只接受可表示为 SDL signed-millisecond timeout 的非负有界值，并在
Platform owner thread 上与 `PollEvents()` 共享不可重入 event-pump guard。backend 调用
`SDL_WaitEventTimeout(nullptr, timeout)`：只探测 availability，不取走产品 event；返回值明确区分
`EventAvailable`、`TimedOut` 与 SDL native failure。被唤醒后仍必须由下一次 `PollEvents()` 唯一取出、
转换和排序事件。

不引入只转发容器的 `MultiWindowManager`，也不广播原始输入 event。未来跨窗口快捷键由 product command
owner 基于 focused window 与明确 command scope 决定。当前 Application 产品路径仍只拥有一个 primary
Window；typed position/visibility/state control、parent relation、retirement quarantine、owned display snapshot、
pointer query/capture/passthrough、bounded wait、targeted lifecycle events 与 fail-closed capability query
以及 bounded event coalescing 已进入真实 Platform path，但 ImGui viewport owner 仍属于 M1 后续批次，
不能把 Platform 基础误写成产品级
detached viewport 已完成。

完成后，编辑器才可把 Inspector / Asset Browser 等面板放到独立窗口中，利用 OS 原生拖放和多显示器。

#### DPI 感知详解

**问题**：4K 显示器（3840×2160）在 200% DPI 下，逻辑分辨率是 1920×1080。窗口逻辑坐标 (1920,1080) 对应物理像素 (3840,2160)。

**Platform 层策略**：

Windows Editor 的 process default DPI awareness 由 `duct_editor.exe` 自己的 embedded application
manifest 在进程入口前确定，不由 Platform lifetime 所有。`duct_platform`、SDL backend 与独立 native
startup presentation 都不得调用 `SetProcessDpiAwarenessContext()` 或其他 process setter；它们只消费并
验证既定 Per-Monitor V2 contract，避免 Project Manager、CLI 与 native-first 启动路径因首个 HWND
创建顺序得到不同的进程模式。

| 概念 | 含义 | 用途 |
|------|------|------|
| Window Size | 逻辑像素（用户感知的窗口大小） | UI 布局、鼠标坐标 |
| Framebuffer Size | 物理像素（实际渲染目标尺寸） | Vulkan 创建 Swapchain |
| Display Scale | FramebufferSize / WindowSize | 每轴缩放因子 |

```
// 示例：200% DPI
window.GetLogicalSize().Unwrap()      → (960, 540)   // 逻辑像素
window.GetFramebufferSize().Unwrap()  → (1920, 1080) // 物理像素
window.GetDisplayScale()     → 2.0

// Vulkan surface 创建用
VkExtent2D extent = { framebufferWidth, framebufferHeight };
```

**DPI 变化事件**：用户将窗口拖到不同 DPI 的显示器时：
1. SDL 发送 `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED`
2. Platform 转换为 `WindowEvent::DPIChanged { newScale, newFramebufferSize }`
3. Rendering 层重建 Swapchain 到新物理尺寸
4. UI 层重新布局

#### Native file/folder dialogs

`engine/platform/native_dialog.h` owns native open-file、save-file 和 folder selection API。上层
editor/application 代码只传 `platform::Window*` owner、title、filters、initial directory 和 default
filename，不直接 include SDL/Win32。

平台实现文件按 backend-private 边界拆分：`sdl3/platform_sdl3.cpp` 拥有 SDL init/shutdown、
event pump 和 `Platform::CreateWindow()` composition；`sdl3/pointer_routing_sdl3_internal.*` 拥有 scoped SDL
pointer hints、typed capture state machine 与 typed relative-pointer state machine；`sdl3/event_wait_sdl3_internal.*` 拥有 bounded wait native
boundary 与共享 event-pump reentrancy guard；`sdl3/display_snapshot_sdl3_internal.*` 负责 display
查询、归一化与 invariant validation，`sdl3/multi_window_capabilities_sdl3_internal.*` 负责 active video
backend 的 fail-closed capability resolution；`sdl3/window_sdl3.cpp` 拥有 `Window`
lifecycle、placement、text input、display scale 和 chrome-mode public glue；`sdl3/cursor_sdl3.cpp`
拥有 SDL cursor cache；`native_dialog.cpp` 拥有 SDL3 dialog wrapper；`sdl3/sdl3_event_converter.cpp`
是唯一 SDL event → `platform::Event` 转换点；`sdl3/vulkan_surface_sdl3.cpp` 拥有 SDL Vulkan
surface bridge；Windows custom chrome 的 DWM metrics、HWND resolve 和 hit-test 映射 helper 位于
`win32/window_chrome_win32.*`，SDL `Window::Impl` subclass / WndProc 接线位于
`win32/window_chrome_sdl3_win32.cpp`，不进入 public platform headers。

```
Result<NativeDialogOperation> BeginOpenFileDialog(const NativeFileDialogDesc& desc);
Result<NativeDialogOperation> BeginSaveFileDialog(const NativeFileDialogDesc& desc);
Result<NativeDialogOperation> BeginSelectFolderDialog(const NativeFolderDialogDesc& desc);

Result<NativeDialogOperationResult> NativeDialogOperation::Poll() const;

Result<std::optional<std::filesystem::path>> OpenFileDialog(const NativeFileDialogDesc& desc);
Result<std::optional<std::filesystem::path>> SaveFileDialog(const NativeFileDialogDesc& desc);
Result<std::optional<std::filesystem::path>> SelectFolderDialog(const NativeFolderDialogDesc& desc);
```

契约：

- cancel = `Ok(std::nullopt)`，不是失败，也不是 silent success。
- selected path = `Ok(path)`；backend 返回空 path 是 `InvalidPath`。
- backend/SDL failure = `Err`，保留 SDL error message。
- SDL3 dialog location/result strings are UTF-8 by contract. `native_dialog.cpp` converts them only
  through the Core path codec; invalid UTF-8 returns an explicit path/backend error, while the public
  descriptor/result continues to own `std::filesystem::path` and has no `MAX_PATH` business limit.
- Duct API 要求 owner window 非空，即使底层 SDL 允许 `NULL` parent；这是为 custom chrome / modal
  parenting 留下不可绕过的产品约束。
- SDL3 dialog 是 asynchronous callback API；产品路径必须优先使用 `Begin*Dialog()` 得到
  `NativeDialogOperation`，并在正常 frame loop 中 `Poll()`，不能用阻塞等待替代 application event routing。
- 完成只发布一次：SDL callback 与测试 seam 走同一个发布点，首次完成后重复完成不生效，也不会覆写
  已存结果；这是对仍存活 State 的重复发布保证，`NativeDialogBackendAccess` 的重复完成返回
  `InvalidData`，`Poll()` 在完成后重复调用幂等（同一结果或同一 Err）。SDL callback 的 userdata
  包装由首次回调接管并销毁，不支持对同一 userdata 重复调用回调；测试 seam 不证明这种行为。
- SDL callback 只持有 operation `State` 的 `shared_ptr`，并只经该 State 发布完成，不捕获、不触碰
  owner `Window` 或原生窗口。owner window 或 `NativeDialogOperation` 先销毁时，callback-held State
  仍存活到 callback 返回；平台销毁不得提前释放该 State，也不能让迟到 callback 变成悬空访问。
- 多请求准入是消费者合同：平台不提供全局 dialog gate 或排队，同一时刻允许存在多个 pending
  operation；需要的产品 owner（Project Manager、DocumentController、ProjectAssets 等）各自在
  owner 侧维护唯一 pending 槽并冻结相关交互，平台不替它们把关。
- 正常关窗路径：持有 pending operation 的产品 owner 必须在 owner window 关闭时返回
  `CloseDecision::Defer`，继续在 frame loop 中 poll；callback 完成后才允许请求 application quit，
  不能让 Escape 或普通输入绕过该生命周期边界。Platform/窗口销毁不 join、不取消 pending dialog
  （SDL3 没有取消能力），进程退出也不等待未完成的 completion，未触发的 callback State 随进程退出
  交 OS 回收。
- `OpenFileDialog()` / `SaveFileDialog()` / `SelectFolderDialog()` 仍保留为阻塞 wrapper，服务测试和窄
  utility 路径；它们等待期间会 pump SDL events，但不是 editor/workspace/launcher 的产品 workflow，
  产品 UI 禁止调用这些 wrapper。
- backend completion / no-callback 测试 seam 位于 `native_dialog_backend_internal.h` 的
  `platform::detail::NativeDialogBackendAccess`，不是 `native_dialog.h` 的正式产品 API；产品代码不能手动
  创建或完成 dialog operation。seam 的 state-based completion 模拟 owner/Operation 已销毁后到达的
  SDL callback，用于验证 callback-held State 生存期。
- filters 会先复制到 operation-owned 字符串存储，再生成稳定的 backend pointer views；properties、
  filter views 和 callback state 均至少存活到 callback 完成。调用方 descriptor 可以在
  `Begin*Dialog()` 返回后立即销毁；editor-app 只能消费 platform API，不能直接调 SDL dialog。

#### OS file manager reveal

`engine/platform/file_manager.h` owns the product-facing "reveal this project path in the OS file
manager" seam. Editor code calls `RevealPathInFileManager(path)` instead of using ShellExecute、
Explorer 或 xdg-open directly.

契约：

- empty path = `InvalidPath`。
- missing path = `FileNotFound`。
- Windows backend uses Explorer through `ShellExecuteW` and returns Err if the OS rejects the
  request.
- Unsupported backends return explicit Err; they do not silently no-op.

---

### 2. Input System

将原始硬件输入抽象为引擎统一的输入模型。核心分层：

```
┌──────────────────────────────────────┐
│         Action Map (JSON)            │ ← 用户可配置
│   "Jump" → Space / Gamepad.A         │
├──────────────────────────────────────┤
│       Input Context Stack            │ ← 上下文切换
│   Gameplay → UI → Editor → Global    │
├──────────────────────────────────────┤
│       Action Processor               │ ← 组合、和弦、修饰键
├──────────────────────────────────────┤
│     Device State (每帧快照)           │ ← 原始设备数据
│   Keyboard | Mouse | Gamepad | Touch │
├──────────────────────────────────────┤
│     SDL3 Raw Events                  │ ← OS 事件 → 引擎
└──────────────────────────────────────┘
```

#### 输入设备抽象

##### Keyboard

```
KeyboardState (每帧快照):
  keysDown: bitset<SDL_NUM_SCANCODES>    // 当前帧按住的键
  keysPressed: bitset<SDL_NUM_SCANCODES> // 本帧刚按下的键
  keysReleased: bitset<SDL_NUM_SCANCODES>// 本帧刚释放的键
  keyDuration[key]: float                // 按键持续按住时间（秒）
  modifiers: ModifierFlags               // Ctrl/Shift/Alt/Super
```

**KeyCode 枚举**：不再包装 SDL keycode，直接使用 SDL 的 `SDLK_*`。通过别名提供可读性：
`Key::W`, `Key::Space`, `Key::LeftShift`, `Key::Escape` 等（本质是 `SDLK_*` 的 `constexpr` 别名）。

**文本输入**：区别于按键输入——IME 组合、死键处理：
```
Input.GetTextInput() → string (本帧输入的 UTF-8 文本)
Input.IsTextInputEnabled() → bool
Input.SetTextInputEnabled(bool)  // 控制 IME 激活
```

##### Mouse

```
MouseState (每帧快照):
  position: float2            // 窗口逻辑坐标
  delta: float2               // 帧内移动量（像素）
  wheelDelta: float2          // (垂直滚轮, 水平滚轮)
  buttonsDown: bitset<5>      // Left, Right, Middle, X1, X2
  buttonsPressed: bitset<5>   // 本帧刚按下
  buttonsReleased: bitset<5>  // 本帧刚释放

MouseMode 枚举:
  Absolute      // 默认模式，鼠标自由移动（OS 光标）
  Relative      // 隐藏光标 + 相对移动量（FPS 视角）
  Captured      // 光标锁定到窗口中心（编辑器 WASD 飞行）
  Confined      // 光标限制在窗口内（窗口化游戏）

Input.SetMouseMode(mode)
Input.GetMouseMode() → MouseMode
Input.SetCursorVisible(bool)        // 控制 OS 光标显示
Input.SetCursorShape(CursorShape)   // 系统光标图标（箭头/手型/I型等）
Input.WarpMouse(position: int2)     // 将光标移动到指定位置
```

**CursorShape 枚举**：`Arrow`, `TextInput`, `Crosshair`, `ResizeAll`, `ResizeNS`, `ResizeEW`, `ResizeNESW`, `ResizeNWSE`, `Hand`, `Wait`, `Progress`, `NotAllowed`

**鼠标灵敏度**：在 Action Map 中通过 scale 配置，不在设备层做变换。

##### Gamepad

SDL3 的 Gamepad API 将不同手柄（Xbox、PlayStation、Switch）统一为标准布局：

```
GamepadState (每帧快照):
  isConnected: bool
  name: string                  // "Xbox Series X Controller"
  type: GamepadType             // Xbox / PlayStation / Nintendo / Generic

  // 按钮（统一布局）
  buttonsDown: bitset<SDL_GAMEPAD_BUTTON_COUNT>
  buttonsPressed: bitset<...>
  buttonsReleased: bitset<...>

  // 轴（范围为 -1.0 ~ 1.0）
  leftStick: float2             // (-1,-1) 到 (1,1)
  rightStick: float2
  leftTrigger: float            // 0.0 ~ 1.0 (LT)
  rightTrigger: float           // 0.0 ~ 1.0 (RT)

// 统一按钮标签（SDL Gamepad API 自动映射）
GamepadButton 枚举:
  A (South), B (East), X (West), Y (North)
  DPad_Up, DPad_Down, DPad_Left, DPad_Right
  LeftShoulder (LB), RightShoulder (RB)
  LeftStick (L3), RightStick (R3)
  Start, Back (Select), Guide (Home)
  Misc1, Misc2 (额外的桨/按钮)
  Touchpad (PS4/PS5)

GamepadAxis 枚举:
  LeftX, LeftY, RightX, RightY
  LeftTrigger, RightTrigger
```

**Gamepad 连接/断开**：热插拔支持——插入时触发 `GamepadConnected` 事件，拔出时触发 `GamepadDisconnected`，Action Map 自动 fallback 到键盘绑定。

**多手柄支持**：`Input.GetGamepad(index)` → GamepadState，index 0-3（最多 4 个手柄）。

**Dead Zone（死区）**：摇杆在物理上不可能精确归零，需设置死区：
```
GamepadConfig:
  leftStickDeadzone: float = 0.15   // 15% 死区
  rightStickDeadzone: float = 0.15
  triggerThreshold: float = 0.05    // 扳机触发阈值
```

轴值在死区内的→归零，死区外的→remap 到 [0, 1] 保证全范围。

##### Touch（预留）

为未来触屏设备预留接口，Phase 0 不实现：

```
TouchState:
  fingers: Finger[]
  Finger:
    id: uint64
    position: float2
    pressure: float (0-1)
    state: Down | Moved | Up
```

---

#### Action Map 系统

Action Map 是输入系统的核心——它将物理按键抽象为命名的"动作"，实现游戏逻辑与具体按键的完全解耦。

##### 动作类型

| 类型 | 输出 | 典型用途 |
|------|------|----------|
| **Digital** | `bool`（单帧）/ `float`（持续） | 跳跃、射击、交互 |
| **Analog1D** | `float (-1.0 ~ 1.0)` | 油门/刹车、缩放 |
| **Analog2D** | `float2 (-1,-1) ~ (1,1)` | 移动方向、视角旋转 |
| **Analog3D** | `float3` | 飞行 / 6DOF 控制 |

##### 绑定（Binding）

每个 Action 可以有多个绑定，按优先级求值：

```
Action "Move":
  type: Analog2D
  bindings:
    - { device: keyboard, composite: { W: [0, -1], S: [0, 1], A: [-1, 0], D: [1, 0] } }
    - { device: gamepad, axis: LeftStick, deadzone: 0.15 }
    - { device: gamepad, axis: DPad, deadzone: 0.0 }

Action "Jump":
  type: Digital
  bindings:
    - { device: keyboard, key: Space, scale: 1.0 }
    - { device: gamepad, button: A_South }
    - { device: mouse, button: Middle }

Action "Fire":
  type: Digital
  bindings:
    - { device: mouse, button: Left }
    - { device: gamepad, trigger: RightTrigger, threshold: 0.5 }
```

##### 修饰键与和弦（Chord）

```
Action "QuickSave":
  type: Digital
  chord: [Control, S]          // Ctrl+S = 快速保存

Action "EditorDelete":
  type: Digital
  bindings:
    - { chord: [Delete] }                   // Delete 键
    - { chord: [Shift, Delete] }            // Shift+Delete

// 和弦要求：所有修饰键必须先按住，然后动作键按下时触发
```

和弦检测逻辑：
1. 每帧检查 chord 中所有修饰键是否处于按住状态
2. 若修饰键全部按住，且动作键在本帧刚按下 → 触发
3. 若修饰键在本帧释放，取消可能触发的动作

##### 按下/释放/按住 检测

| 查询方法 | 返回 | 行为 |
|----------|------|------|
| `GetAction("Jump")` | float | 当前帧的输入值（持续） |
| `GetActionDown("Jump")` | bool | 本帧刚按下（仅一帧为 true） |
| `GetActionUp("Jump")` | bool | 本帧刚释放（仅一帧为 true） |
| `GetActionPressed("Jump")` | float | 按住持续时间（秒） |

##### Hold & Tap 检测

```
Action "Interact":
  type: Digital
  holdThreshold: 0.3           // 按住 0.3 秒触发 Hold
  bindings: [...]

// 查询
Input.GetActionDown("Interact")    // Tap：按下瞬间
Input.GetActionHold("Interact")    // Hold：持续超过 holdThreshold
Input.GetActionPressed("Interact") // 按住时长（秒）
```

##### 双击/多击（后续扩展）

Phase 0 不实现，接口预留给 UI 场景：
```
Input.GetActionTapCount("Interact") → int  // 1=单击, 2=双击
```

#### Action Map 配置格式（JSON）

完整 JSON 格式，支持所有绑定类型：

```json
{
  "version": 1,
  "actions": {
    "MoveForward": {
      "type": "Analog1D",
      "bindings": [
        {
          "device": "keyboard",
          "composite": { "W": 1.0, "S": -1.0 }
        },
        {
          "device": "gamepad",
          "axis": "LeftStickY",
          "scale": -1.0,
          "deadzone": 0.15,
          "curve": "linear"
        }
      ]
    },
    "MoveRight": {
      "type": "Analog1D",
      "bindings": [
        {
          "device": "keyboard",
          "composite": { "D": 1.0, "A": -1.0 }
        },
        {
          "device": "gamepad",
          "axis": "LeftStickX",
          "deadzone": 0.15
        }
      ]
    },
    "Look": {
      "type": "Analog2D",
      "bindings": [
        {
          "device": "mouse",
          "axis": "Delta",
          "scale": [0.002, 0.002]
        },
        {
          "device": "gamepad",
          "axis": "RightStick",
          "scale": [2.0, 1.5],
          "deadzone": 0.15,
          "curve": "quadratic"
        }
      ]
    },
    "Jump": {
      "type": "Digital",
      "bindings": [
        { "device": "keyboard", "key": "Space" },
        { "device": "gamepad", "button": "A_South" }
      ]
    },
    "Sprint": {
      "type": "Digital",
      "bindings": [
        { "device": "keyboard", "key": "LeftShift" },
        { "device": "gamepad", "button": "LeftStick" }
      ]
    },
    "Pause": {
      "type": "Digital",
      "bindings": [
        { "device": "keyboard", "key": "Escape" },
        { "device": "gamepad", "button": "Start" }
      ]
    },
    "EditorFocus": {
      "type": "Digital",
      "bindings": [
        { "device": "keyboard", "chord": ["LeftControl", "F"] }
      ]
    }
  }
}
```

**轴响应曲线（Curve）**：

| 曲线 | 公式 | 用途 |
|------|------|------|
| `linear` | `y = x` | 默认 |
| `quadratic` | `y = x * abs(x)` | 精细瞄准 + 快速转向 |
| `cubic` | `y = x³` | 极精细控制 |
| `sqrt` | `y = sqrt(abs(x)) * sign(x)` | 快速响应 |

#### 输入上下文栈（Input Context Stack）

**问题**：同一按键在不同场景下应触发不同的 Action。例如：
- **游戏时**：E → 交互（开门/拾取）
- **UI 界面时**：E → 确认（按钮点击）
- **编辑器时**：E → 旋转工具

**解决方案**：Input Context Stack——以栈方式 push/pop 上下文，顶部上下文优先消费输入。

```
// 全局上下文（永远在栈底，最低优先级）
InputContext "Global":
  "Pause" → Escape
  "Console" → Grave (`)

// 游戏上下文
InputContext "Gameplay":
  "MoveForward" → W/S
  "Jump" → Space
  "Interact" → E

// UI 上下文（栈顶时覆盖 Gameplay）
InputContext "UI":
  "UINavigate" → W/A/S/D or ArrowKeys
  "UIConfirm" → E / Enter
  "UIBack" → Escape

// 编辑器上下文
InputContext "Editor":
  "EditorMove" → W/A/S/D (右键按住时)
  "EditorSelect" → MouseLeft
  "EditorRotate" → E
  "EditorScale" → R
```

**上下文激活规则**：
```
输入流程:
  1. 遍历 Context Stack 从上到下
  2. 对当前事件，查找当前 context 是否有绑定的 Action
  3. 若找到 → 消费事件，停止向下查找
  4. 若未找到 → 传递给下一个 context
  5. 所有 context 都未消费 → 丢弃事件

Context Stack 操作:
  InputContextManager:
    PushContext(name)          // 推送新上下文（如打开 UI 面板时）
    PopContext()               // 弹出当前上下文
    ReplaceContext(name)       // 替换当前上下文（如进入新菜单）
    GetCurrentContext() → name
    EnableContext(name, bool)  // 暂时禁用某上下文而不弹出
```

**实际使用示例**：

```
// 打开背包→进入 UI 上下文
InputContext.Push("UI")

// 关闭背包→退出 UI 上下文
InputContext.Pop()

// 游戏暂停→覆盖 UI 上下文
InputContext.Push("PauseMenu")  // 暂停菜单中，只有"取消暂停"有效

// 编辑器 Play Mode→切换上下文
InputContext.Replace("Editor", "Gameplay")  // 从编辑切换到游戏
```

---

### 3. Event Pipeline

`Platform::PollEvents()` 是唯一 SDL product event pump：先通过 registry 把 backend identity 解析为
generation-checked `WindowId`，再转换为 Duct `Event`、执行有界合并，最后发布只读的当帧 ordered snapshot。
Platform 不订阅、不广播，也不决定 primary/auxiliary 的产品语义。

#### 事件类型体系

```text
Event { EventType type, WindowId windowId, fixed union payload }

process event（invalid WindowId）:
  Quit

targeted window facts:
  WindowClose
  WindowResize { logical width, height }
  WindowFramebufferResize { physical width, height }
  WindowInteractiveResizeBegin / WindowInteractiveResizeEnd
  WindowFocus { gained }
  WindowDisplayScaleChanged { scale }
  WindowMoved { virtual-desktop logical x, y }
  WindowPointerEnter / WindowPointerLeave
  WindowMinimized / WindowRestored

targeted input:
  KeyDown / KeyUp { key, normalized modifiers, backend diagnostic mask, repeat }
  MouseMove { PointerEventPositionData, dx, dy }
  MouseButtonDown / MouseButtonUp { PointerEventPositionData, button }
  MouseWheel { PointerEventPositionData, dx, dy }
  TextInput { bounded UTF-8 bytes }
```

这份列表就是当前 `event.h` contract；gamepad/display-hotplug/app-background/file-drop 等理论事件不在
当前 public `EventType` 中，不能从本章其余 planned prose 推断为已实现。

`PointerEventPositionData` 是 mouse motion/button/wheel 的统一坐标合同：

```cpp
struct PointerEventPositionData {
    WindowLocalLogicalPosition local;
    DesktopLogicalPosition desktop;
    bool hasLocal;
    bool hasDesktop;
};
```

SDL3 backend 的三类事件都携 local；desktop 只在 capability 与 ordered window origin 同时可信时携带。
button-only legacy event 保持两项 validity 为 false，consumer 只更新按键状态并保留既有位置。`Input` 永远
读取 local，即使同一 event 的 desktop 有效；未来 multi-viewport ImGui adapter 才读取 desktop。

#### Ring Buffer 设计

事件队列采用固定大小的 Ring Buffer（环形缓冲区）。storage 在 Platform 创建时按正数 budget 一次分配，
`PollEvents()` 内不会扩容：

```
EventQueue (固定大小 ring buffer):
  capacity: platform::InitDesc.eventQueueCapacity  // default 256
  events: Event[capacity]
  head/tail/count: size_t      // Platform owner thread only

  写入（主线程，帧内）:
    poll SDL events → PushCoalescing(event)
    仅白名单 window fact 在同一 barrier segment 内按 (EventType, WindowId) 合并
    合并成功 → 保留最后 payload/position，并把 retained fact 移到最后 occurrence
    无法合并且 count == capacity → explicit PoolExhausted diagnostic

  读取（主线程，PollEvents 尾部）:
    Drain() → bounded frameEvents snapshot，保持 queue order

  下一 Poll epoch 开始：
    Clear() → head = tail = count = 0
```

**设计选择——为何不用 Callback？**
- Push-based callback 需要在注册/注销时做同步，且无法控制消费顺序
- Ring Buffer 让主循环完全控制事件处理时机和顺序
- 无虚函数：Event 是固定布局 value type，消费逻辑是 switch
- 所有事件存储在创建时固定的连续内存块中，不把 event flood 转化为内存增长

#### 事件消费模型

当前没有 `EventDispatcher`、`Subscribe` 或 `BroadcastEvent`。事件由 owner 按确定顺序直接调用 consumer。

| source / consumer | 当前真实路径 | WindowId 政策 | M1 边界裁决 |
|---|---|---|---|
| SDL close/resize/focus/key/mouse/text | `sdl3_event_converter.cpp` 在 registry resolve 后构造 `Event` | process Quit 之外必须是 live typed target；SDL 允许的零-ID unowned pointer event 在 pump 边界丢弃 | Platform boundary 已闭合 |
| Win32 / generic interactive resize | native/custom signal 先携 SDL window ID 回到 `Platform::PollEvents()`，再走同一 registry | begin/end 也必须 targeted | Platform boundary 已闭合 |
| `Window::RequestClose()` | 只向 SDL queue 注入该 lease 的 native close request；converter 再生成 typed close | 不直接设置 process quit | Platform boundary 已闭合 |
| `Platform::ShouldQuit()` | 只在 `SDL_EVENT_QUIT` 后为 true | `WindowClose` 永不修改 | Platform boundary 已闭合 |
| `application/event_routing.cpp` | process Quit、primary close 与 supplemental owner 是三个 closed route；live unowned non-primary event fail closed | primary 以 `EngineContext::primaryWindowId` 比较；aux 必须由唯一 captured owner claim | M1-C 已闭合 |
| `WindowResizeCoalescer` / presentation target resize | coordinator 只观察 primary；supplemental resize 只进入 owning render path/target | 每次都按 typed WindowId/target identity 配对 | M1-C/RHI v3 已闭合 |
| Editor UI host / ImGui input | Project Manager Disabled 保持 primary-only；正式 Editor 与 Required lab 按 WindowId 将 aux 事件只交 viewport owner | aux input 不进入 global `Input`，primary 未消费 input 才进入 | M1-D/M1-E engine seam 与 Editor 产品 opt-in 已闭合 |
| `labs/*` | lab 是 deletable leaf；`multi_window_lab` 复用真实 Application/Platform route，少数 native proof 有自有隔离 loop | 不建立第二套产品 event bus | 只提供证据，不是产品 source |

Platform contract test 可以直接创建 2/4 个 hidden ordinary windows；Application 的
primary/supplemental owner map 现已落地。正式 Editor 显式选择 Required 并作为唯一 supplemental owner；
Project Manager 保持 single-window/Disabled。任何 future product 也不得通过 Platform broadcast 或让
global `Input` 接收所有 target 来绕过唯一 owner。

```text
当前 Application 顺序:
  Platform::PollEvents
    -> for Event in Platform::GetEvents()
       -> process Quit
       -> primary resize / render path / close decision
       -> supplemental owner-only HandleEvent
       -> live unowned non-primary: Err
       -> only unconsumed primary input: Input::ApplyEvent
```

#### 线程安全

```
线程模型:
  - 事件 pump/转换/合并/Drain：仅 Platform owner thread
  - 不跨 Poll epoch：下一次 PollEvents 开始时清空内部 queue
  - EventQueue 不暴露给 Job System worker，也不是跨线程消息通道
```

不论 SDL backend 的理论线程能力如何，Duct contract 都要求 `PollEvents()` 与 `WaitForEvents()` 在创建
Platform 的 owner thread 上调用，并用同一个 non-reentrant pump guard 串行化。

---

### 4. Timing

提供高精度计时，支持可变帧率和固定物理步进。

#### 时钟系统

```
Timer 接口:
  Tick() → deltaTime: float        // 标记帧开始，返回距上次 Tick 的秒数
  GetDeltaTime() → float           // 最近一次 Tick 的 delta（秒）
  GetSmoothDeltaTime() → float     // 指数平滑后的 delta（减少尖峰）
  GetTotalTime() → float           // 引擎启动到现在的总时间（秒）
  GetFPS() → float                 // 当前帧率（1 / smoothDeltaTime）
  GetFrameCount() → uint64         // 总帧数

  // 时间缩放
  SetTimeScale(scale: float)       // 1.0=正常, 0.5=慢动作, 0.0=暂停
  GetTimeScale() → float
  GetScaledDeltaTime() → float     // deltaTime * timeScale（物理用真实时间）

  // 固定步进
  GetFixedTimestep() → float       // 默认 1/60 = 0.01666...
  SetFixedTimestep(step: float)
  GetAccumulator() → float         // 物理累加器当前值（供 Game Loop 用）
```

#### 帧时间统计

```
FrameStats (每帧更新):
  deltaTime: float           // 原始帧间隔
  smoothDeltaTime: float     // EMA 平滑：0.95 * prev + 0.05 * current
  fps: float
  frameTimeAvg_60: float     // 最近 60 帧的平均帧时间
  frameTimeMin_60: float     // 最近 60 帧的最小帧时间（最快帧）
  frameTimeMax_60: float     // 最近 60 帧的最大帧时间（最慢帧 / spike）
  totalFrameCount: uint64
  totalTime: float

  用途：编辑器 FPS 显示、性能图表、Profiler 标记
```

#### 帧衔接（Frame Pacing）

SDL3 提供了比 SDL2 更精细的呈现控制：

```
FramePacing 配置:
  presentMode: PresentMode

PresentMode 枚举:
  Immediate               // 不等待（最低延迟，可能撕裂）
  Fifo                    // VSync On（标准 FIFO 队列）
  FifoRelaxed             // 掉帧时撕裂（Adaptive VSync）
  Mailbox                 // 三重缓冲最新帧（低延迟无撕裂）[推荐默认]

  实现:
    SDL_SetHint(SDL_HINT_RENDER_VSYNC, "1") 对 SDL_GPU 后端
    Vulkan 层通过 VK_PRESENT_MODE_* 控制
```

**帧时间平滑算法**：

```
// EMA (指数移动平均) — 默认
alpha = 0.05
smoothDt = (1 - alpha) * smoothDt + alpha * rawDt

// 去尖峰版：若 rawDt > 2 * smoothDt，则使用 smoothDt（忽略单帧 spike）
if rawDt > 2.0 * smoothDt:
    smoothDt = smoothDt  // 忽略此帧
else:
    smoothDt = (1 - alpha) * smoothDt + alpha * rawDt
```

#### 固定物理步进

物理模拟需要固定步长以保证确定性。使用"自由前进的时钟 + 累加器"模式（Free the Physics）：

```
Game Loop 中的物理步进:

accumulator = 0.0
fixedStep = 1.0 / 60.0           // 60Hz 物理

while running:
    realDt = Timer.Tick()          // 真实帧时间
    accumulator += realDt
    accumulator = min(accumulator, maxAccum)  // 防螺旋（最大 0.25s）

    while accumulator >= fixedStep:
        Physics.Tick(fixedStep)    // 固定步进物理
        accumulator -= fixedStep

    // 渲染插值：alpha = accumulator / fixedStep
    Render(alpha)                  // 物理状态插值到渲染时间
```

---

### 5. Clipboard

操作系统剪贴板访问，主要用于编辑器和文本输入：

```
Clipboard:
  GetText() → string
  SetText(text: string)
  HasText() → bool

  SDL3 API:
    SDL_GetClipboardText()
    SDL_SetClipboardText()
    SDL_HasClipboardText()
```

编辑器复制粘贴、控制台文本操作等场景使用。

---

### 6. Platform Backend 边界

当前没有 public `IPlatformBackend` 或可注入 mock backend。`Platform` / `Window` 通过 PIMPL
隔离 SDL，backend-private policy 通过 `detail` internal headers 做纯测试。未来若替换 SDL，也必须
保持同一 public `Result`、move-only Window lease、typed identity、owner-thread、ordered event 与
bounded-budget 合同；不得借替换 backend 新增第二个 raw event pump、public `PostEvent` 或 broadcast
seam。

---

## 接口（供上层调用的完整 API 摘要）

> **按照 error-policy.md 规范，所有可能失败的初始化、创建、加载操作返回 `Result<T>`。状态查询类 API 保留 `bool`。**

### E1-A 实装的 public contract（当前代码实际存在）

以下是 E1-A batch 落地后、`engine/platform/` 下已实际存在的 public API；上面接口摘要为设计意图，
以本节为准（已核实代码）：

```cpp
// ── EventType（event.h）──────────────────────────────────────────
// 新增于 E1-A：
EventType::TextInput                   // UTF-8 文本输入
EventType::WindowDisplayScaleChanged   // 显示缩放变化
EventType::WindowMoved                 // 虚拟桌面 logical position
EventType::WindowPointerEnter
EventType::WindowPointerLeave
EventType::WindowMinimized
EventType::WindowRestored

// WindowMoved payload 复用统一坐标类型：
union Event::Data {
    WindowLogicalPosition windowMoved;
    // ...其他 payload
};

// ── TextInputData（POD，event.h）───────────────────────────────────
struct TextInputData {
    static constexpr uint8_t kMaxUtf8Bytes = 32;
    char utf8[kMaxUtf8Bytes + 1] = {}; // payload + 尾部 NUL
    uint8_t length = 0;      // 有效字节数，永远 <= kMaxUtf8Bytes
};
// 长文本按 code-point 边界拆成多个 TextInput event；禁止拆半个 code point；禁止静默截断。

// ── WindowDisplayScaleData（POD，event.h）──────────────────────────
struct WindowDisplayScaleData {
    float scale = 1.0f;
};
// SDL_GetWindowDisplayScale() 返回 0.0f 时 → 转换器返回 Err，不产生事件。

// ── SDL event converter（sdl3/sdl3_event_converter.h）──────────────
// 从单输出 bool 改为 0..N 输出 + Result<void>：
struct SdlEventWindowContext {
    WindowId id;
    SDL_WindowID nativeId;
    SDL_Window* window;  // backend-private resolved native pointer
};
Result<void> ConvertEvent(const SDL_Event& sdlEvent,
                          const SdlEventWindowContext& windowContext,
                          std::vector<Event>& outEvents);
// unsupported event → 0 outputs, Ok()
// SDL_EVENT_TEXT_INPUT  → 1..N TextInput events (split on code-point boundary)
// SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED → 1 event if scale != 0.0f, else Err
// targeted event 缺 resolved WindowId 或 native ID 与 context 不一致 → Err；converter 不自行查 registry。
// SDL 明确允许的零-ID mouse motion/button/wheel 在 PollEvents 进入 converter 前作为 unowned input 丢弃。

// ── Platform::PollEvents()（platform.h）────────────────────────────
Result<void> PollEvents();
// 转换器 Err 和 event queue overflow 均作为显式 Err 返回；Platform 不重复记录同一错误，
// post-ready Application owner 统一记录一次并决定继续运行。
// 只有 process Quit 设置 Platform::ShouldQuit()；WindowClose 只产生 targeted event。
// unknown/stale/retired SDL window target 做有界 diagnostic 后丢弃，不广播、不退出。

enum class platform::EventWaitOutcome : uint8_t { EventAvailable, TimedOut };
Result<platform::EventWaitOutcome> WaitForEvents(std::chrono::milliseconds timeout);
// owner-thread-only、不可与 PollEvents 重入；不移除 queued product event；拒绝负值和 native narrowing。

// ── M1-A typed window identity（window_id.h / window.h）────────────
struct WindowId {
    uint32_t index;
    uint32_t generation;
    bool IsValid() const noexcept;
};
WindowId Window::Id() const noexcept;
// WindowId 只在当前进程 lifetime 内有效，不持久化；Window move 保持 ID，moved-from Window ID 无效。
// 所有 SDL video/window API 在 Platform owner thread 校验后调用；stale、retiring、cross-thread 或
// owner-outlived Window 操作不会触碰 SDL。

// ── Window 文本输入生命周期（window.h）─────────────────────────────
Result<void> SetTextInputEnabled(bool enabled);   // SDL_StartTextInput / StopTextInput
Result<bool> IsTextInputEnabled() const;           // SDL_TextInputActive；非法 lease → Err
Result<void> SetTextInputArea(const TextInputRect& rect, int32_t cursorPos);
                                                   // SDL_SetTextInputArea；逻辑坐标
// SDL 失败 → Err；未初始化 Window → Err

// ── Window surface intent（platform.h）─────────────────────────────
enum class WindowSurfaceIntent : uint8_t {
    NativeHandleOnly,  // 创建普通 native window；不声明 SDL Vulkan capability
    VulkanSurface,     // SDL window 必须可用于 Vulkan surface 创建
};

struct WindowDesc {
    // existing title/size/vsync/highDpi/chrome fields...
    WindowSurfaceIntent surfaceIntent = WindowSurfaceIntent::VulkanSurface;
};
// Platform::CreateWindow 是唯一 intent -> SDL property 映射点。
// 未知 intent = InvalidData；SDL property 设置失败 = PlatformFailure；均不静默 fallback。

// ── Window OS 光标生命周期（window.h）───────────────────────────────
enum class CursorShape : uint8_t {
    Arrow,
    TextInput,
    Crosshair,
    ResizeAll,
    ResizeNS,
    ResizeEW,
    ResizeNESW,
    ResizeNWSE,
    Hand,
    Wait,
    Progress,
    NotAllowed,
};

Result<void> SetCursorShape(CursorShape shape);  // 设置 OS cursor 形状
Result<void> SetCursorVisible(bool visible);     // 显示 / 隐藏 OS cursor
// SDL cursor object 由 Window 后端懒创建并缓存，Window 销毁时 RAII 清理。
// 当前 v0 editor/runtime 路径通过 active/main Window 驱动 SDL 当前 OS cursor 状态；
// 同进程内按 SDL current cursor 语义生效。多窗口/viewport 分离后需升级为显式 cursor controller。
// SDL 创建/设置/显示隐藏失败 → Err；未初始化 Window → Err；不静默 fallback。

// ── Window 显示缩放查询（window.h）──────────────────────────────────
Result<float> GetDisplayScale() const;
// SDL_GetWindowDisplayScale() == 0.0f → Err（不静默返回 1.0f）

// ── TextInputRect（window.h，POD）───────────────────────────────────
struct TextInputRect {
    int32_t x = 0, y = 0, width = 0, height = 0;  // SDL 窗口逻辑坐标
};

// ── Key modifier normalization（event.h / input.h）────────────────
enum class KeyModifier : uint8_t { Ctrl, Shift, Alt, Gui };
struct KeyModifierFlags {
    uint8_t bits = 0;
    bool Has(KeyModifier modifier) const;
};

// Event::KeyData 同时保留：
//   modifiers = backend-neutral Ctrl/Shift/Alt/Gui flags（产品/editor 代码使用）
//   mods      = raw backend modifier mask（仅 backend diagnostics / low-level tests）
// SDL3 converter 是唯一知道 SDL_KMOD_* bit layout 的产品路径。
Input::GetModifiers() -> KeyModifierFlags;
```

**坐标说明**：`SetTextInputArea` 使用 SDL window/logical 坐标（逻辑像素），与 `GetLogicalSize()` 的坐标系一致。ImGui 后端（E1-C）在把光标位置传给此 API 前，需要除以 `DisplayFramebufferScale`（= framebuffer / logical）做换算。

```
// ═══════════════════════════════════════════
// 生命周期
// ═══════════════════════════════════════════

Platform::Create(desc: platform::InitDesc) → Result<Platform>
  platform::InitDesc:
    appName: const char* = "Duct Engine"
    enableGamepad: bool = false
    windowSystemPreference: WindowSystemPreference = Automatic
    pointerRouting: PointerRoutingPolicy = SingleWindowDefault
    eventQueueCapacity: size_t = 256 // 每个 Poll epoch 的 fixed positive budget

// ═══════════════════════════════════════════
// 窗口
// ═══════════════════════════════════════════

platform.CreateWindow(desc: WindowDesc) → Result<Window>
platform.GetEvents() → const vector<Event>&
// Platform 不指定 main/focused product owner，也不返回可复制 Window 集合；上层持有 move-only leases。

Window:
  // 尺寸与位置
  Id() → WindowId
  GetLogicalSize() → Result<int2>             // 逻辑像素
  GetFramebufferSize() → Result<int2>         // 物理像素
  GetPosition() → Result<WindowLogicalPosition>
  SetPosition(WindowLogicalPosition) → Result<void>
  GetDisplayScale() → Result<float>           // DPI 缩放

  // 状态
  IsVisible() → Result<bool>
  IsFocused() → Result<bool>
  IsMinimized() → Result<bool>
  IsMaximized() → Result<bool>

  // 操作
  Show(WindowShowActivation) → Result<void>
  Hide() → Result<void>
  Activate() → Result<void>           // 请求置前并获得输入焦点
  Minimize() → Result<void>
  ToggleMaximize() → Result<void>
  SetTitle(title: string_view) → Result<void>
  SetOpacity(float) → Result<void>
  SetAlwaysOnTop(bool) → Result<void>
  SetParent(optional<WindowId>) → Result<void>
  SetPointerInputMode(WindowPointerInputMode) → Result<void>
  BeginRetirement() → Result<WindowRetirementBeginReport>
                                            // outer Err = 未转换；Ok = 已 quarantine

  // Vulkan 关键接口
  GetNativeHandle() → Result<NativeWindowHandle>  // HWND / X11 Window / Wayland Surface
  GetRequiredVulkanExtensions() → string[]   // VK_KHR_surface + 平台扩展
  CreateVulkanSurface(instance: VkInstance) → Result<VkSurfaceKHR>

// ═══════════════════════════════════════════
// 显示管理
// ═══════════════════════════════════════════

DisplayManager:
  GetDisplays() → DisplayInfo[]
  GetPrimaryDisplay() → DisplayInfo
  GetDisplayForWindow(window) → DisplayInfo
  GetDisplayAt(point: int2) → DisplayInfo?

Platform pointer routing:
  GetPointerRoutingPolicy() → Result<PointerRoutingPolicy>
  GetGlobalPointerPosition() → Result<DesktopLogicalPosition>
  GetPointerFocusWindowId() → Result<optional<WindowId>>
  SetPointerCapture(optional<WindowId>) → Result<PointerCaptureUpdateOutcome>

// ═══════════════════════════════════════════
// 事件
// ═══════════════════════════════════════════

Platform event pipeline:
  PollEvents() → Result<void>         // owner-thread-only；唯一 native event consumer
  GetEvents() → const vector<Event>&  // 上次成功/失败 Poll 已转换出的 bounded ordered snapshot
  ShouldQuit() → bool                 // 只代表 process Quit
  // 无 Subscribe / BroadcastEvent / PostEvent public API

// ═══════════════════════════════════════════
// 输入 — 原始设备
// ═══════════════════════════════════════════

Input:
  // 键盘
  GetKeyDown(key: KeyCode) → bool
  GetKeyUp(key: KeyCode) → bool
  GetKeyHeld(key: KeyCode) → bool
  GetKeyDuration(key: KeyCode) → float
  GetModifiers() → KeyModifierFlags
  GetTextInput() → string
  EnableTextInput(bool)

  // 鼠标
  GetMousePosition() → float2
  GetMouseDelta() → float2
  GetMouseWheel() → float2
  GetMouseButtonDown(button) → bool
  GetMouseButtonUp(button) → bool
  GetMouseButtonHeld(button) → bool
  SetMouseMode(mode: MouseMode)
  SetCursorVisible(bool)
  SetCursorShape(shape: CursorShape)

  // Gamepad
  GetGamepadCount() → int
  GetGamepad(index: int) → GamepadState
  IsGamepadConnected(index: int) → bool

// ═══════════════════════════════════════════
// 输入 — Action Map
// ═══════════════════════════════════════════

InputActionManager:
  LoadActionMap(path: string) → Result<ActionMap>    // 从 JSON 文件加载
  ReloadActionMap() → Result<void>                   // 热重载（编辑器开发用）
  GetAction(name: string) → float     // 持续值
  GetActionDown(name: string) → bool  // 本帧刚按下
  GetActionUp(name: string) → bool    // 本帧刚释放
  GetActionPressed(name: string) → float  // 按住时长（秒）
  GetAction2D(name: string) → float2  // 二维输入（摇杆/鼠标）

// ═══════════════════════════════════════════
// 输入上下文
// ═══════════════════════════════════════════

InputContextManager:
  PushContext(name: string)
  PopContext()
  ReplaceContext(name: string)
  GetCurrentContext() → string
  EnableContext(name: string, enabled: bool)

// ═══════════════════════════════════════════
// 计时
// ═══════════════════════════════════════════

Timer:
  Tick() → float                      // delta time（秒）
  GetDeltaTime() → float
  GetSmoothDeltaTime() → float
  GetTotalTime() → float
  GetFPS() → float
  GetFrameCount() → uint64
  SetTimeScale(scale: float)
  GetTimeScale() → float
  GetScaledDeltaTime() → float
  GetFixedTimestep() → float
  GetAccumulator() → float
  ResetAccumulator()                  // 场景切换时重置累加器

// ═══════════════════════════════════════════
// 剪贴板
// ═══════════════════════════════════════════

Clipboard:
  GetText() → string
  SetText(text: string)
  HasText() → bool
```

---

## SDL3 初始化与关闭流程

### 初始化流程

`Platform::Create(desc)` 是唯一初始化入口：

1. 获取进程内唯一 SDL ownership；并验证 `appName`、正数 event budget、窗口系统与 pointer routing
   policy。
2. 保存并应用由 Platform 生命周期独占的 SDL hints，随后设置 SDL app metadata。
3. 创建 PIMPL、固定容量 `EventQueue` 与 generation domain-backed window registry。
4. 调用 `SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | optional SDL_INIT_GAMEPAD)`；任一步失败均返回
   `Result<Platform>::Err`。
5. 根据实际 video driver 配置 pointer capability，注册内部 interactive-resize event type，并发布
   owner-thread lifetime witness。

`Application` 在 Platform 创建成功后另行调用 `CreateWindow()` 创建 primary Window。Platform 创建过程
不会隐式创建主窗口，也不负责初始化 `Input`、`Timer`、`ActionMap` 或 Clipboard facade。

### 关闭流程

所有 move-only Window lease 必须先于 Platform 释放。Platform 析构时在 owner thread 释放 pointer
capture、使 lifetime witness/registry link 失效、诊断仍存活的 lease、调用 `SDL_Quit()`，最后恢复它
接管前的 process-global SDL hints。不存在需要注销的 event subscription。

---

## 错误处理策略

按照 `01-core/error-policy.md` 规范，Platform 层错误处理遵循以下合约：

| 场景 | 处理 |
|------|------|
| 重复 Platform ownership、非法创建参数或不支持的窗口系统 policy | `Result<Platform>::Err`，不创建半初始化 Platform |
| SDL metadata / hint / init / private-event 注册失败 | `Result<Platform>::Err(ErrorCode::PlatformFailure, ...)` |
| 启用 Gamepad 后 SDL 子系统初始化失败 | 整体 `Platform::Create()` 返回 `Err`，不静默降级 |
| 窗口创建失败 | `Result<Window>::Err(ErrorCode::PlatformFailure, "Window creation failed")` |
| Vulkan surface 创建失败 | `Result<VkSurfaceKHR>::Err(ErrorCode::PlatformFailure, "Vulkan surface creation failed")` — 透传给调用方 |
| 事件队列超预算（安全合并后仍满） | 保留已有有序事件，拒绝新事件并返回包含 type/window/count/capacity 的显式 Error |
| Window / Platform owner-thread 违规 | 返回 `ErrorCode::InvalidState`；析构路径记录可诊断错误 |
| DPI 变化 | 非错误，正常事件处理 |

Ring Buffer 超预算与 owner-thread 违规在所有构建配置中都是显式错误，不依赖 debug-only assert。
销毁顺序违规同样会留下包含 live lease 数量的诊断，不允许被无声吞掉。

---

## 线程安全保证

| 子系统 | 线程约束 | 说明 |
|--------|----------|------|
| Window | 主线程 only | SDL3 窗口操作必须在创建线程 |
| Input Device State | Application owner thread only | `BeginFrame()` 后只应用 product owner 选中的 input event |
| ActionMap 查询 | 主线程 only | 查询设备状态快照，无锁 |
| EventQueue (内部) | Platform owner thread only | 同一 `PollEvents()` 内转换、合并、Drain |
| Timer | 主线程 only | Tick() 在帧初调用 |
| Clipboard | 主线程 only | SDL 剪贴板 API 可在任意线程，但简化限制 |

**核心原则**：Platform window/event API 由创建 Platform 的 owner thread 驱动；跨线程调用显式失败。

---

## 设计决策

| 决策 | 理由 |
|------|------|
| SDL3 而非 GLFW | SDL3 同时提供窗口、事件、Gamepad 与 native handle bridge；Duct 仍将全部窗口/event pump 操作限定在 Platform owner thread |
| Action Map 而非原始输入 | 解耦按键绑定与游戏逻辑；方便编辑器可视化配置；多设备输入自动统一；玩家可自定义键位 |
| 事件用固定容量 Ring Buffer 而非 Callback | owner thread 完全控制时序；连续预分配 storage 不因 flood 增长；仅安全白名单 fact 可在同一 Poll epoch 合并 |
| DPI 感知内置 | 4K 显示器必须；FrameBufferSize 与 WindowSize 分离；DPI 变化时自动通知上层重建 Swapchain |
| InputContext Stack | 解决"同一按键不同模式"问题；栈模型直观；层级化覆盖（Global → Gameplay → UI → PauseMenu） |
| 输入设备状态"帧快照"模型 | 每帧初采集所有设备状态为不可变快照；帧内所有查询基于同一快照，保证一致性；避免"同一帧内，按键在 ECS System A 是 pressed，在 System B 是 released" |
| 固定时间步进累加器（Free the Physics） | 物理确定性；可变帧率下渲染平滑（插值 alpha）；防螺旋（clamp 累加器上限） |
| PIMPL + internal policy seam，而非 public backend interface | 隔离 SDL implementation detail；纯 policy 可测试；避免为了假想替换面扩散 public mock/broadcast API |
| 主线程限定几乎所有 API | 与 SDL3 的线程模型兼容；简化同步逻辑（无锁）；游戏引擎天然的主线程驱动架构 |
| SDL3 Gamepad API（统一按钮标签） | 自动映射不同手柄到标准布局；无需每个手柄品牌单独适配；触摸板/陀螺仪等高级功能可访问 |
| TEXTINPUT 与 KeyDown 分离 | IME 组合输入（中文/日文）不能简单映射为按键；编辑器文本输入需独立处理 |
| owner 直接分发，而非 EventBus 优先级/广播 | source 只产出 typed target；Application 已按 process → primary → supplemental owner → primary global Input 的确定顺序分流 |
| 不实现 Input Recording/Replay（Phase 0） | 复杂度高；当前用纯 converter fixture 与受控 SDL hidden-window integration test 提供确定证据，不增加 public event injection seam |

---

## 被依赖

- `02-core-foundation.md` — I/O 和 Threading 部分通过虚拟接口间接依赖
- `03a-rendering-rhi.md` — 渲染需 Window 的 native handle 创建 Vulkan surface + swapchain 尺寸
- `12-application.md` — Application 拥有 Platform/primary Window，直接 `PollEvents()` 并按产品顺序分发 typed event
- `24-camera.md` — 相机控制使用 `Input.GetAction()` / `Input.GetMouseDelta()`
- `11-editor.md` — 当前编辑器宿主仍只消费 primary Window event；future opt-in 可使用已落地的 supplemental owner seam
- `10-scripting.md` — Lua 脚本通过 ActionMap 查询输入
- `13-runtime-ui.md` — 当前 ImGui consumer 由 Application/render path 直接调用，先于 global `Input::ApplyEvent`
- `30-debugging.md` — ImGui 控制台和 CVar 通过 ActionMap 绑定快捷键（如 `~` 键）
