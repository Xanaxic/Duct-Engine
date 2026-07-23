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
failure、异步 user-exit event、确定性 close/join 和 target-private WIC/DirectWrite/Direct2D compositor。步骤 6 已闭合 pure physical
resolver、初始 cursor-monitor/真实 DPI/native placement/selected-tier compositor、运行中 `WM_DPICHANGED`
transactional target/tier rebuild、delayed reveal、background safe-zone native drag 与 `WM_EXITSIZEMOVE`
monitor/layout 归一化。pure animation owner 以调用方提供的单调时间生成 400 ms 省略号、120 ms 事实进度
插值和当前 gate 的低亮活动光；native message loop 只在下一相位边界唤醒并重绘。Linux backend 已以
typed `StartupWindowUnavailable` 闭合。S1-E 已由上层 `duct_editor_app` 在真实 CLI/Project Manager →
Workspace bootstrap 路径消费本模块；产品 session、visual spec、资源根解析和 readiness 仍归各自上层 owner，
不进入本模块。

## 依赖

- Duct module 只依赖 `duct_core` 的 `Result<T>` / `Error` contract；
- 不依赖 `duct_platform`、SDL、Application、Editor UI、DGUI/ImGui 或 RHI；
- Windows backend 仅 PRIVATE 链接 `user32`、`ole32`、`windowscodecs`、`dwrite` 与 `d2d1`；这些系统库
  不进入 public contract，也不污染 `duct_platform`。HWND render target 由系统 DWM 合成，不建立 engine
  RHI device/swapchain。

## 模块划分

- `startup_window.h`：platform-neutral owned data model、capability 和 move-only opaque handle；
- `startup_window_internal.h`：validation、owner-only snapshot/terminal mailbox 与窄 integration test seam；
- `startup_window.cpp`：纯 validation、UTF-8 contract、sequence/progress/terminal mailbox 实现；
- `startup_window_layout.*`：不访问 OS/文件系统的整数物理 sizing、signed-desktop placement、density tier
  selection、固定设计槽位 transform、background hit region 与 completed-move policy；
- `startup_window_animation.*`：不访问 OS/文件系统/时钟的单调动画状态机，拥有省略号、事实进度插值、
  gate activity pulse 与下一次视觉相位 deadline；
- `linux/startup_window_linux.cpp`：Linux public symbol owner；只返回 typed unavailable capability/diagnostic，
  不创建 native state/thread 或接触 startup assets；
- `win32/startup_window_win32.cpp`：creator-thread public handle/factory、failure observation、test seam；
- `win32/startup_window_thread_win32.cpp`：dedicated STA thread、隐藏 HWND/message loop、create handshake 与
  reveal/animation deadline 调度和 native cleanup；`startup_window_win32_internal.h` 是 public handle、thread
  与 compositor 的 target-private state contract；
- `win32/startup_window_monitor_win32.*`：cursor-monitor/primary fallback、`WM_DPICHANGED` suggested-bounds
  monitor resolution、signed physical work area、HWND DPI 查询、physical layout 应用与 postcondition；
- `win32/startup_window_image_win32.*`：只解码当前选中 tier 的 cache-on-load WIC PNG/JPEG 并核对实际像素；
- `win32/startup_window_text_win32.*`：隔离 DirectWrite factory、per-font private collection、UTF-8→UTF-16
  转换、format/trimming 与 Unicode draw；
- `win32/startup_window_compositor_win32.*`：D2D HWND target、device-dependent bitmap/brush、dirty-slot redraw、
  move-only staged reconfiguration 和 bounded recreate policy。三个技术 owner 都只由 native thread 创建、
  访问和销毁。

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
8. preferred client 是冻结的 800 × 450 DIP / 16:9 design grid；给定 signed physical work area 与非零 DPI，
   resolver 以 64-bit 整数计算 32 DIP margin、70% 双维上限和 `q <= 200`，输出严格 `16q × 9q` client、
   signed centered origin，并选择第一个不低于 `2q%` 的 catalog tier，禁止低密度上采样。

Windows `StartupWindow` 额外固定：

1. capability 和 native thread 都验证 executable 已通过 manifest 建立 Per-Monitor V2 awareness，不调用
   process/thread DPI setter 篡改全局 contract；
2. `Create` 在 creator thread 校验 spec/sequence 0 snapshot；专用 STA thread 优先选择 cursor 所在 monitor，
   无法解析时显式记录 diagnostic 并回退 primary；先在该 monitor 中心创建隐藏 1×1
   `WS_POPUP + WS_EX_TOOLWINDOW` HWND 以取得真实 `GetDpiForWindow` 结果；
3. native thread 把 signed physical work area 与 DPI 交给 pure resolver，再用 `SetWindowPos` 一次应用最终
   client geometry；进入 compositor 前必须核对 client/window bounds、最终 monitor 和 DPI 均与解析结果一致；
4. main thread 不读写 HWND，只向 native thread queue 投递 snapshot notification；close event 可在消息队列
   空闲时立即唤醒 thread，message loop 不 busy-spin；
5. `Update/Close` 强制 creator-thread affinity。异步 failure first-wins、单次交付并保留原始
   `NativeErrorCode`，没有后续 Update 消费时由 terminal `Close` 在 join 后返回；用户来源 `WM_CLOSE`
   不销毁 HWND、不进入 failure mailbox，而是通过线程安全 `IStartupWindowEventSink` 请求上层退出；
6. 首次 `Close` 无论 terminal success/failure 都先 join；重复 Close 为 Ok；显式 Close 后 Update 为
   `InvalidState`；析构与 move assignment 具有 no-throw close/join fallback；
7. compositor 只选择并读取 resolver 指定的 density tier，其他文件不会被 Create 预读；WIC 只接受真实
   PNG/JPEG container，decoded dimensions 必须匹配该 tier metadata；完整 source image 映射到精确 physical
   client，lower-bound tier contract 禁止低密度上采样，cache-on-load bitmap 使 target 重建不重复读文件；
8. 两个 bundled TTF 各自建立 isolated DirectWrite private collection，不调用全局字体注册 API；每次
   snapshot draw 前均用显式长度和 `MB_ERR_INVALID_CHARS` 转换五段 UTF-8 文本；
9. Create handshake 只有在 WIC decode、private font/text format、D2D HWND target、bitmap/brush 和 initial
   full draw 全部成功后才返回；成功的 `Update()` 仍只表示 mailbox/message 投递，不伪称同步 present；
10. initial/WM_PAINT 做 full redraw；snapshot update 依赖 retain-contents，只恢复六个经 `q/50` 变换后的
    physical dirty slots，再在同一 physical scale 下绘制动态 overlay；bitmap 和 target 均钉在 96 DPI，
    避免图片 metadata 引入隐性单位换算、source crop 或二次缩放；
11. `EndDraw == D2DERR_RECREATE_TARGET` 只允许一次 device-dependent resource rebuild + full-frame retry；
    同一 draw 第二次失败立即进入 sticky terminal，保留失败 HRESULT，不无限重试；
12. `WM_DPICHANGED` 必须提供相等的非零 X/Y DPI 与有效 suggested bounds；native thread 从 bounds 解析目标
    monitor/work area，latest-wins 收拢同步重入，再解析 layout。tier 改变时先把新 WIC image 解码到 move-only
    staging owner，之后才应用 HWND geometry；D2D resize 与新 bitmap 均成功后才交换 live layout/image/bitmap，
    被替换资源保留到首次 full draw 返回。任何阶段失败都关闭 presentation、保留首个 diagnostic 并转 headless。
13. reveal deadline 由单调递增的 `GetTickCount64` 在 presentation lifetime 建立时冻结；native message loop
    通过有限 timeout 等待，不另建 timer thread、不 busy-spin。deadline 到达时只有 live HWND、compositor 和
    initial snapshot 齐备才能以 `SW_SHOWNOACTIVATE` 显示；到期前 Close event 优先终止且永不调用
    `ShowWindow`，显示失败进入既有 sticky terminal/headless 路径。
14. `WM_NCHITTEST` 把六个 transformed overlay slots 保持为 `HTCLIENT`，只把 client 内其余 background
    映射为 `HTCAPTION`，窗口移动交给 Windows 原生 move loop。`WM_EXITSIZEMOVE` 在 native thread 重新查询
    实际 HWND bounds、target monitor/work area 与 DPI；target sizing/tier 不变时保留用户选择的 origin 并
    原子更新 monitor/layout owner，policy 改变时复用事务式 reconfiguration。native move 若意外改变 fixed
    client size 或任何查询失败，presentation 进入 sticky terminal/headless。
15. 用户来源 `WM_CLOSE`（包括 Splash 获得焦点时的 Alt+F4）只调用 event sink；Splash 保持可更新、可响应，
    直到上层完成 Application/渲染资源回收并以 `Aborted` 终结 startup transaction，terminal observer 才
    调用内部 `Close()` 唤醒并 join native thread。窗口没有可见关闭按钮；`SW_SHOWNOACTIVATE` 保留，但不
    使用 `WS_EX_NOACTIVATE`/`MA_NOACTIVATE`，因此用户主动聚焦后仍可用系统关闭快捷键退出卡住的启动。
16. `StartupWindowAnimation` 只接受不回退的调用方单调毫秒值：status base text 的尾部 0..3 个点按
    400 ms 循环，progress 在 120 ms 内向已接受的 exact rational fact 插值且不超前/回退，activity 只覆盖
    target fact 之后一个尚未获得的 gate interval，绝不改变 fill endpoint。动画帧按绝对 epoch/interpolation
    phase 计算下一 deadline，迟到时跳过已错过 sample，不累积漂移、不追帧突发；可见/测试抑制显示后约
    30 Hz，idle 时只为下一次 400 ms 文字变化唤醒。合法 `uint64_t` gate 若在 `double` presentation precision
    中坍缩为零宽则不画 activity，也不为不可见 pulse 持续调度。
17. Linux 不伪造可用 backend：`QueryCapability()` 返回携带 Platform diagnostic 的 typed
    `StartupWindowUnavailable`，`Create()` 返回同一显式 Err；不会创建假的 headless handle、native thread，
    不读取 startup assets，也不把 presentation 缺失注册成被跳过的 engine startup 工作量。
18. dependency boundary 必须机器执行：startup source 不得 include Application、product app、editor UI、
    rendering/RHI、SDL 或 Dear ImGui；startup target 只链接 `duct_core` 与审定 Win32 compositor libraries；
    production 仅 `duct_editor_app` 可 PRIVATE 消费，unit tests 可直链；`duct_platform` 不得链接 startup target
    或 `d2d1`/`dwrite`/`windowscodecs`。

## 设计决策

- layout 在 Create 前验证和冻结；运行期不能注册任意 element/callback；
- 普通文字不复用 filesystem path codec；模块先做 platform-neutral UTF-8 validation，未来 Win32 backend
  仍用显式长度的 native conversion；
- snapshot mailbox 是 product/main producer 到 native window consumer 的唯一视觉数据共享面；反向只允许
  无参数、`noexcept` 的 `IStartupWindowEventSink::OnUserExitRequested()`。platform 模块不认识
  Application/Editor，产品 sink 只能写线程安全取消信号，不能在 native thread 销毁窗口或终结事务；
- hidden HWND 已是 compositor 的真实 lifetime owner，且初始 sizing/placement 已接入；只有 reveal deadline
  到达且 native presentation 仍有效时才调用 `ShowWindow(SW_SHOWNOACTIVATE)`，public main thread 仍只知道
  opaque state；target-private test factory 可抑制真实显示并观测 reveal state，不向产品 API 暴露测试开关；
- physical resolver 是 platform-neutral pure policy：100%/150%/200%/300% 等 catalog 扩展都走同一
  lower-bound selection，不读取任何图片；Win32 monitor owner 把选择结果交给 WIC/compositor；
- DPI reconfiguration 不靠 rollback 伪装可恢复：prepare 失败不改 HWND/live resources；apply/commit 失败后
  presentation 立即 terminal，不允许半更新 state 继续服务；
- drag policy 不复制第二套 Win32 坐标常量：fixed overlay slots 的 pure hit-region resolver 是唯一几何依据；
  completed-move pure decision 只在 sizing tuple 不变时采用 native origin，否则回到目标 monitor 的标准
  resolver/reconfiguration；
- animation policy 不读系统时钟、不建 timer thread、不在 snapshot 中伪造 frame；pure owner 返回当前
  frame 与下一相位相对 deadline，native thread 将它与 reveal deadline 合并到同一个可中断 message wait。
  status 字段是事实 base text，动画尾点由 presentation 单点拥有；
- Linux policy 通过 capability variant 表达不可用；产品 startup session 负责记录一次 warning 后继续真实
  startup transaction，presentation backend 不吞错、不模拟成功；
- Win32 create fault、user-exit request、async failure 与 responsiveness 使用 internal deterministic seam 测试；
  seam 不进入 public API；
- runtime 已拥有 selected-tier 文件存在性、container/decode、actual dimensions 与 DirectWrite font
  load；repo asset gate 已对完整 1x/2x/4x catalog 的 hash、16:9、ICC/sRGB、opaque pixel、density、字体授权和
  provenance 执行版本化校验。该 gate 属于产品 loose bundle，不上移到 platform module；
- `duct_platform` 保持零 2D compositor link。任何 production reverse dependency 都是架构违规。

## 当前缺口

Windows repo-run 产品路径已经拥有 `EditorStartupSession`、固定 visual spec、专用 1x/2x/4x clean-plate/font
bundle 和真实 bootstrap 接线；Linux 继续显式 typed-unavailable 并 headless 执行同一 startup transaction。
仍未关闭的是正式可见 Splash 的视觉 oracle、焦点与黑/白帧人工门，真实 150% Project Manager 视觉门，
以及 install/package staging。Linux native compositor/deferred-show 也未实现；因此不能宣称最终视觉或
installed distribution 已完成。

## 验证

`duct_test_startup_window_model` 共 47 个 `no_window` cases：4 个 pure animation cases 覆盖 400 ms 省略号、
120 ms 插值/中途 retarget、不超前/回退、绝对相位 deadline、下一 gate pulse、`uint64_t` presentation
precision collapse 和单调时间拒绝；7 个 pure layout cases 覆盖规格表全部 sizing fixtures、严格
16:9/70% cap、负坐标居中、额外 150% tier lower-bound selection、固定 slot transform 和 invalid/unusable
monitor facts，并验证 overlay/background hit region、同 sizing policy 跨 monitor 保留 native origin、policy
改变触发 reconfigure 和意外 resize fail-closed；其余 cases 用进程唯一临时 fixture 生成 1×/2×/4×
PNG、JPEG/BMP、复制真实
TTF，并在嵌入同款 Per-Monitor V2 manifest 的隐藏 HWND 上覆盖真实 cursor-monitor/DPI layout 与 covering
tier、96→144 DPI staged reconfiguration、缺失新 tier 的 sticky WIC HRESULT/headless close、PNG/JPEG decode、
container/size rejection、missing image/invalid font cleanup、Unicode draw、bounded target recreate，以及
responsiveness、move-only/owner thread、Close/RAII/terminal observation。reveal 用例验证 500 ms deadline
不会提前、测试抑制路径到期后被观测，以及 5 s deadline 前 Close 不会尝试显示。真实 native hit-test seam
覆盖 `HTCAPTION`/`HTCLIENT`，completed-move seam 覆盖实际 `SetWindowPos` → `WM_EXITSIZEMOVE` → layout
origin adoption。新增长阶段 activity case 在至少 10 秒不更新 snapshot 的期间消费 330 个有界 native
deadline draw，并在中点完成 responsiveness probe 与实际 move/`WM_EXITSIZEMOVE` 归一化。当前 23 个 Win32
cases 各 repeat-until-fail 10 轮，共 230 次通过；所有用例经 target-private factory 保持 hidden，不执行
生产 `ShowWindow` 路径。

Linux target 在 GCC 与 Clang 下均链接；同一 test executable 运行 24 个 pure model/layout/animation/mailbox
cases，加 2 个 Linux-only capability/Create cases，共 26/26 `no_window` cases。Linux-only cases 核对 typed
variant、diagnostic code/subsystem/message、无 native code，以及 Create 不返回伪成功 handle。

`tools/check_include_boundaries.py` 与 `tools/build_test/audit_build_graph.py` 分别执行 source include 与 CMake
link contract，均已接入 Linux CI/WSL verification。7 个新增 checker fixtures 覆盖允许路径及非法 include、
consumer、PUBLIC product exposure、upper-layer/SDL dependency 和 `duct_platform` native-library leak；Python
tools 全套 175/175 cases 通过，当前仓库实扫为 0 error/0 warning。

产品消费证据位于上层而不是本模块：`duct_test_editor_startup_session` 18 个无窗口 cases 锁定 transaction
snapshot → 产品文案/subject/progress → presentation update 与 terminal close；
`duct_test_editor_startup_visual_spec` 3 个 cases 锁定 800×450 DIP、固定 slots、palette、120 ms reveal 和
loose asset catalog；Windows-only `duct_test_editor_startup_native_product` 通过真实
`config/engine.toml` → `ResolveEditorProductResourceRoot()` 路径，在始终抑制显示的 Per-Monitor V2 HWND 上
用 WIC/DirectWrite/Direct2D 解码正式 1x/2x/4x JPEG 与字体、绘制 Unicode，并验证 96/144/192/288 DPI 的
800×450/1200×675/1344×756/2400×1350 physical layout 与 1x/2x/2x/4x tier。repo asset checker 另有
7/7 cases；这些自动证据不替代上述可见人工门。
