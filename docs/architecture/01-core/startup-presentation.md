---
id: startup-presentation
layer: 1
title: Startup Presentation
status: v0
path: engine/platform/startup_presentation/
group: core
cmake_targets: [duct_startup_presentation]
depends_on: [core]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L1: Startup Presentation

## 职责

`duct_startup_presentation` 是与 SDL `duct_platform` 分离的 platform-family 静态库。它最终只负责一个
冻结布局的原生启动 presentation：消费 owned visual snapshots、显示固定背景/文字/progress slots，并在
终态确定性收口 native 资源。它不是通用 UI renderer，不拥有 Editor/Application/RHI 工作，也不执行
startup transaction。

当前 S1-D foundation 已落纯数据 visual contract、创建前 validation、跨线程 latest-wins mailbox，以及
Windows move-only handle、专用 native thread、隐藏 HWND/message loop、create handshake、sticky terminal
failure 与确定性 close/join；尚无 native compositor 或产品接线。

## 依赖

- Duct module 只依赖 `duct_core` 的 `Result<T>` / `Error` contract；
- 不依赖 `duct_platform`、SDL、Application、Editor UI、DGUI/ImGui 或 RHI；
- Windows lifecycle backend 仅 PRIVATE 链接 `user32` / `ole32`；当前不链接 WIC、DirectWrite、Direct2D
  或 DWM。后续 compositor 系统库只能 PRIVATE 链入本 target，禁止进入 `duct_platform`。

## 模块划分

- `startup_window.h`：platform-neutral owned data model、capability 和 move-only opaque handle；
- `startup_window_internal.h`：validation、owner-only snapshot/terminal mailbox 与窄 integration test seam；
- `startup_window.cpp`：纯 validation、UTF-8 contract、sequence/progress/terminal mailbox 实现；
- `win32/startup_window_win32.cpp`：creator-thread public handle/factory、terminal observation、test seam；
- `win32/startup_window_thread_win32.cpp`：dedicated STA thread、隐藏 HWND/message loop、create handshake 与
  native cleanup；`startup_window_win32_internal.h` 是两者 target-private state contract。后续 compositor
  继续挂在 native thread owner，不回塞 public handle 文件。

## 当前接口与不变量

`StartupSplashSpec` 冻结 assets、六个 slots、字体/颜色/typography、placement 和 reveal delay。
`StartupSplashSnapshot` 只携五段 owned 单行 UTF-8 文本、sequence、bounded rational progress 和当前 gate
activity fact。当前 validation 固定：

1. background density catalog 至少包含 100/200/400，所有 tier 非零、唯一、严格升序；
2. physical path 必须为 absolute，expected pixels 必须与 preferred DIP size 和 density metadata 一致；
3. preferred client 与 slot geometry 必须 finite/positive，slot 位于 bounds 内且互不重叠；
4. RGBA channel 位于 `[0,1]`，font path、typography、placement、reveal delay 全部 fail-closed；
5. public text 必须是无 control/newline 的合法单行 UTF-8；progress denominator 非零且 numerator 不越界；
6. bootstrap snapshot 固定 sequence 0 且 progress 为零。mailbox 后续只接受更大的 sequence 和不回退的
   exact rational progress；重复、stale、invalid、regressing update 不得覆盖已接受 snapshot；
7. mailbox 只保留最新 pending owned snapshot，consumer `TakeLatest()` 后 slot 为空。fraction 比较不做
   cross multiplication，避免 `uint64_t` 溢出。

Windows `StartupWindow` 额外固定：

1. capability 和 native thread 都验证 executable 已通过 manifest 建立 Per-Monitor V2 awareness，不调用
   process/thread DPI setter 篡改全局 contract；
2. `Create` 在 creator thread 校验 spec/sequence 0 snapshot，专用 STA thread 完成 COM、window class、隐藏
   `WS_POPUP + WS_EX_TOOLWINDOW` HWND 与 initial snapshot ownership 后，才通过一次性 handshake 返回；
3. main thread 不读写 HWND，只向 native thread queue 投递 snapshot notification；close event 可在消息队列
   空闲时立即唤醒 thread，message loop 不 busy-spin；
4. `Update/Close` 强制 creator-thread affinity。用户关闭和异步 failure first-wins、单次交付；failure 保留
   原始 `NativeErrorCode`，没有后续 Update 消费时由 terminal `Close` 在 join 后返回；
5. 首次 `Close` 无论 terminal success/failure 都先 join；重复 Close 为 Ok；显式 Close 后 Update 为
   `InvalidState`；析构与 move assignment 具有 no-throw close/join fallback。

## 设计决策

- layout 在 Create 前验证和冻结；运行期不能注册任意 element/callback；
- 普通文字不复用 filesystem path codec；模块先做 platform-neutral UTF-8 validation，未来 Win32 backend
  仍用显式长度的 native conversion；
- mailbox 的 mutex 是 product/main producer 与 native window consumer 之间的唯一数据共享面；native
  thread 永不回调 Application/Editor；
- hidden HWND 是 compositor/sizing/reveal 接入前的真实 lifetime owner，不调用 `ShowWindow`，也不伪装成
  已完成视觉；public main thread 只知道 opaque state；
- Win32 create fault、user close、async failure 与 responsiveness 使用 internal deterministic seam 测试；
  seam 不进入 public API；
- background/font 文件存在性、decode、像素内容、色彩空间和 provenance 不属于当前纯模型切片，后续由
  runtime selected-tier validation 与 repo asset gate 分别拥有；
- `duct_platform` 保持零 2D compositor link。任何 production reverse dependency 都是架构违规。

## 当前缺口

尚未实现 WIC background decode、DirectWrite private fonts/text、Direct2D/DWM composition、fixed-slot
physical layout、drag/reveal delay/30 Hz activity animation、DPI/multi-monitor sizing 与 density tier runtime
selection、Linux typed Unavailable、Editor product session/link，以及背景/font assets。因此当前只能宣称
Windows native lifetime foundation，不能宣称可见 Loading 或最终视觉已完成。

## 验证

`duct_test_startup_window_model` 共 22 个 `no_window` cases：除完整 model/mailbox contract 外，还用嵌入同款
Per-Monitor V2 manifest 的真实隐藏 HWND 覆盖 capability、message-loop responsiveness、move-only/owner
thread、Update、幂等 Close、RAII fallback、部分初始化失败 handshake join、ClosedByUser、sticky native
failure 的 Update/Close 两条消费路径与原始 HRESULT；9 个 Win32 cases 额外 repeat-until-fail 20 轮通过。
