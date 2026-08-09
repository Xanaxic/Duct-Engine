# Batch S1 — Editor Startup Loading 可执行规格

Status: S1-D/S1-E implementation and unified automated verification passed; real 150% Project
Manager, visible Splash/focus/black-frame oracle, and final 3200 x 1800 asset replacement remain
manual/product acceptance gates (2026-07-22)

Date: 2026-07-20

Baseline branch: `main`

Baseline commit: `b2c430e0f0ae08b0d9580e42f745163ac27e0a4d`

Parent plan: `docs/plans/editor-startup-and-workspace-v2-plan.md`

Peer foundation spec: `docs/plans/batch-m1-platform-multi-window-foundation-spec.md`

Scope: Editor 从 Project Manager/CLI 项目入口到 Workspace hidden prepared present、show 与 post-show
visible present 完成的启动事务、
可观测进度、Windows 原生 Loading 窗口、失败回 Project Manager；不制作 Workspace Editor UI

## 1. 执行结论

本批次建立一条真正闭合的产品链路：

```text
typed project request
  -> product startup plan
  -> native startup presentation
  -> Application + Editor creation stages
  -> hidden Workspace prepared present
  -> show + post-show visible present confirmation
  -> presentation handoff
```

Loading 不是一张截图，也不是让任意模块注册 callback 的“启动框架”。它由四个正交边界组成：

1. `duct_application` 提供严格的启动 gate、事实进度、终态和首帧 readiness contract；
2. `duct_platform` 只提供 Workspace `Window` 的 visibility/activation/surface-intent contract；
3. 独立 `duct_startup_presentation` 隐藏不依赖 SDL Workspace window、RHI、DGUI/ImGui 的原生
   startup window/thread/compositor；
4. `duct_editor_app` 组合产品 gate、动态文案、视觉规格、ProjectId 交接和失败恢复。

初始化仍是同步、显式 C++ 顺序。S1 不引入 async module graph、通用 task scheduler、插件系统、
runtime shader compiler 或 Asset Database。原有 owner 继续执行原有工作，startup contract 只报告
事实并证明完成边界。

## 2. 事实与决策优先级

1. 用户在本线程确认的目标：暂不制作 Editor UI，只专注 Loading，并让未来预加载/校验能力可接入。
2. `AGENTS.md`、`docs/architecture/CODEBASE_REALITY.md` 与工程规范。
3. 当前源码、CMake 与测试，作为真实入口和能力边界。
4. 本规格；它必须随代码事实修正，不能反过来覆盖代码。
5. 宏观 plan；如与本规格冲突，以本规格的已验证细节为准。

不得用未来架构文档中的 planned 能力覆盖当前代码事实。

### 2.1 UE 参考边界（官方资料）

这里参考 UE 的真实边界，不凭印象复制视觉：

- Epic 的 `FGenericPlatformSplash` 位于 `ApplicationCore`，公开 `Show`、`Hide`、
  `SetCustomSplashImage`、`SetSplashText` 等 platform splash 能力；
- `SetSplashText` 的官方说明就是更新启动/加载进度文字；`RegisterUserSplashText` 要求自定义文字槽在
  splash 初始化前注册，说明布局应预先冻结，而不是运行时组装任意 mini UI；
- UE 5.4 官方 release note 明确 Editor Splash 可移动，并显示 module loading progress；
- UE 官方资料没有规定必须使用某个像素尺寸；`FGenericPlatformSplash::SetProgress` 的说明指向应用图标
  进度，不足以证明 UE Splash 自带本文参考图中的进度条。Duct 的橙色进度条是用户明确要求的产品
   presentation，不冒充 UE API parity。UE 把这一能力放在 `ApplicationCore` 的 platform splash
   边界；Duct 借鉴的是“启动 presentation 独立于 Editor UI/RHI”的边界，不照抄 UE 的静态全局 API。

官方参考：

- <https://dev.epicgames.com/documentation/unreal-engine/API/Runtime/ApplicationCore/FGenericPlatformSplash>
- <https://dev.epicgames.com/documentation/unreal-engine/API/Runtime/ApplicationCore/FGenericPlatformSplash/SetSplashText>
- <https://dev.epicgames.com/documentation/unreal-engine/API/Runtime/ApplicationCore/FGenericPlatformSplash/RegisterUserSplashText>
- <https://dev.epicgames.com/documentation/en-us/unreal-engine/unreal-engine-5.4-release-notes?application_version=5.4>

因此 S1 采用“小型、居中、可移动、独立 platform splash + 冻结文字槽 + 动态文字”的形态；不采用
全屏启动遮罩，也不把高清背景资产尺寸当成窗口尺寸。

### 2.2 SDL3 窗口事实（官方资料）

SDL3 官方说明 `SDL_CreateWindowWithProperties` 未设置 hidden property 时窗口会隐式显示；需要先完成
graphics setup 再显示时，正确顺序是设置 `SDL_PROP_WINDOW_CREATE_HIDDEN_BOOLEAN`、建立 renderer/
graphics resources、最后调用 `SDL_ShowWindow()`。`SDL_ShowWindow()` 只允许主线程调用。这与本规格的
Application main-thread show owner 一致，但“当前两套 RHI 能否在 hidden/cloaked 状态真实 present”
仍必须由 S1-0 证明，不能从 SDL 文档外推。

- <https://wiki.libsdl.org/SDL3/SDL_CreateWindowWithProperties>
- <https://wiki.libsdl.org/SDL3/SDL_ShowWindow>

### 2.3 DXGI Present 事实（官方资料）

Microsoft 的 `IDXGISwapChain::Present` 文档把 `S_OK`、`DXGI_STATUS_OCCLUDED` 和真实失败
分开列为可能返回值；`DXGI_STATUS_OCCLUDED` 表示窗口内容不可见。DXGI status 文档同时
说明 flip-model swapchain 不应返回该状态，而 Duct 当前 D3D12 使用
`DXGI_SWAP_EFFECT_FLIP_DISCARD`。因此这里不预言 hidden-window 一定会 occluded；但也不允许用
`!FAILED(result)` 把所有当前/未来 status 概括成 Presented。必须用显式 classifier + S1-0 实测
同时证明。

- <https://learn.microsoft.com/en-us/windows/win32/api/dxgi/nf-dxgi-idxgiswapchain-present>
- <https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/dxgi-status>

### 2.4 Vulkan Present 事实（官方资料）

Khronos 对两个 swapchain status 的语义是明确而不同的：`VK_SUBOPTIMAL_KHR` 仍会成功 present，
但应在合适时机重建 swapchain；`VK_ERROR_OUT_OF_DATE_KHR` 是 presentation failure，必须先重建
swapchain，之后 presentation 才可能成功。Duct 当前 `VulkanSwapchain::Present()` 把两者都分类为
“continue + request recreation”并返回 `Result<void>::Ok()`，随后 `VulkanFrameExecutor` 无条件生成
`RhiPresentedSubmission`。因此当前 Vulkan 上层证据同样不诚实，不只是 D3D12 有问题。

- <https://docs.vulkan.org/refpages/latest/refpages/source/vkQueuePresentKHR.html>
- <https://docs.vulkan.org/refpages/latest/refpages/source/VK_KHR_swapchain.html>

### 2.5 Windows 进程 DPI 事实（官方资料）

Microsoft 要求进程默认 DPI awareness 在任何依赖 DPI 的 API、尤其任何 UI/HWND 创建前确定，并推荐
由 executable manifest 声明，而不是在运行中调用 `SetProcessDpiAwarenessContext()`。当前
`duct_editor.exe` 的 `editor.rc` 没有嵌入 DPI manifest；若 CLI 直开项目时由 native Splash 先创建
HWND，SDL 随后再尝试建立 DPI awareness 已经太晚。PM 路径又可能因为先启动 SDL 而表现不同。
S1 因此必须把 Per-Monitor V2 设为 **editor executable 的进程级 contract**；manifest 同时保留
legacy `<dpiAware>true/pm</dpiAware>` 与有序 `<dpiAwareness>PerMonitorV2, PerMonitor</dpiAwareness>`，
让旧 manifest parser 有明确降级，而当前受支持 Windows 得到 V2。Splash target 与 SDL 都不得争抢或
迟改进程 DPI 模式。

- <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setprocessdpiawarenesscontext>
- <https://learn.microsoft.com/en-us/windows/win32/hidpi/setting-the-default-dpi-awareness-for-a-process>

## 3. 当前仓库事实

| 事实 | 证据 | S1 影响 |
|---|---|---|
| PM Application 已在 Workspace 启动前完整析构 | `editor-app/app/bootstrap/editor_bootstrap.cpp` | Splash 生命周期必须由 bootstrap/product session 拥有，不能属于 PM Application |
| handoff 已校验 canonical path 与 ProjectId | `editor_bootstrap.cpp`、`editor_app.h` | 保留 typed request；将 expected ProjectId 继续传入 Application 二次读取点 |
| `RunEditor()` 失败当前直接终止 coordinator | `editor_bootstrap.h/.cpp` | 必须新增 pre-ready typed outcome 才能回 PM |
| `Application::Create()` 显式同步初始化 | `engine/application/application.cpp` | 阶段报告包裹真实顺序，不建立另一套执行器 |
| Workspace window 当前创建即显示 | `engine/platform/window.h`、`sdl3/window_sdl3.cpp` | 需补 initial visibility/show/activate contract，消除 Splash 后方窗口闪烁 |
| SDL3 create path 未设置 hidden，且当前无 show API | `engine/platform/sdl3/platform_sdl3.cpp`、SDL3 官方 contract | 默认会隐式显示；S1 必须显式设置 hidden/deferred policy，不能靠启动时序碰运气 |
| SDL create path 已按 `WindowSurfaceIntent` 设置 capability | `platform.h`、`window_surface_policy_sdl3_internal.cpp` | Vulkan 才设置 SDL Vulkan property；D3D12/native-handle-only 不再被强制声明 Vulkan |
| Application 产品 backend 选择入口已闭合 | `rendering_backend_selection.cpp`、`application.cpp`、双 backend Application GPU integration | config 在单点同时决定 surface intent 与 RHI preferred backend，并核验实际 device backend；不允许 fallback |
| RenderPath factory 只有 context + shaderDir | `engine/application/application.h`、`create_render_path.h` | 用 creation-scoped context move owner-scoped gate writer；完整 transaction 不进入 RenderPath/`EngineContext` |
| shader package 是预编译 bytecode + reflection/variant | `engine/rendering/shader_system/shader_library.*` | 文案使用 Loading/Validating packages，不得使用 Compiling shaders |
| pipeline/module 在 render runtime 创建期建立 | `editor-app/app/render/editor_render_path.cpp` | 首帧 required pipeline 失败是 startup fatal |
| UI backend/font/icon/layout 在 Workbench 第一帧懒初始化 | `editor_render_path.cpp` | create-only gate writer 无法合法覆盖这些 frame-time 子步骤；首帧必须使用 Application-owned umbrella readiness gate |
| `RenderOneFrame()->Ok` 不等于 present | `render_frame_transaction.cpp` 对 `RhiSwapchainOutOfDateSubmission` 完成 retire 后返回 `Ok`；现有 unit test 固定该语义 | product frame driver 必须返回 typed completion；readiness 只接受 `Presented`，out-of-date 继续下一帧 |
| acquire-time out-of-date 当前反而是 fatal Err | Vulkan `AcquireNextImage()` 把 `VK_ERROR_OUT_OF_DATE_KHR` 变成 `ErrorCode::SwapchainOutOfDate`；`RenderFrameTransaction` 对任何 `BeginFrame()` Err 都 abort 并向外返回 Err | RHI v3 `BeginPresentationBatch` 必须返回 typed per-target availability；预提交 out-of-date 清理后返回 `RenderFrameNotPresented`，不能回 PM |
| RHI `Presented` 自身仍需 native-status 审计 | D3D12 当前把所有非失败 HRESULT 构造成 `RhiPresentedSubmission`；Vulkan 当前又把 present-time `VK_ERROR_OUT_OF_DATE_KHR` 吞成 `Result<void>::Ok()` 后构造成 Presented | S1-0/S1-C 间必须让只有可证实的 native present success 进入 `Presented`；out-of-date/occluded 映射到已提交但未 present 的 typed outcome，未知 status fail closed |
| RHI `Presented` 当前只携 GPU progress，不携该次 swapchain extent | `rhi_device.h` 的 `RhiPresentedSubmission` 只有 `GpuProgressValue`；Application 若事后查询 swapchain，拿到的不再是与该次 Present 原子绑定的事实 | RHI v3 的 per-target Presented alternative 必须携带提交时捕获的非零 extent，Application 只做类型映射，不从 layout/Window/事后查询猜测 |
| `FramebufferExtent` 已由 resize coordinator 定义 | `engine/application/window_resize_coordinator.h` | app frame completion 复用现有 `app::FramebufferExtent`，禁止在新 header 再定义同名结构 |
| Editor 已有进程级 DPI manifest | `resources/windows/editor.manifest` 作为 `duct_editor` linker manifest 输入；无窗口 executable integration gate 在 bootstrap/SDL/HWND 前同时验证 resource ID 1 内的 legacy `true/pm`、modern `PerMonitorV2, PerMonitor` 与 effective Per-Monitor V2 context | S1-D 后续仍须验证 PM/CLI/Splash/Workspace window awareness 一致；presentation target 不调用进程 DPI setter |
| startup scene 缺失会创建未保存场景；现存文件损坏返回 Err | `editor-app/app/workbench/document/editor_scene_binding.cpp` | 缺失是 recovered；损坏在无错误文档 UI 的 S1 中是 fatal |
| layout 缺失/数据损坏可诊断恢复，但 invariant 错误仍返回 Err | layout manager / DGUI dock layout path | 只允许明确的 recovered，禁止“一律静默默认” |
| 当前 Asset Database 是 tool-side offline target | `tools/asset_database/`、resource architecture docs | S1 不把它接入 Editor runtime |
| 无 runtime shader compiler、driver blob cache、通用 prewarm | `CODEBASE_REALITY.md`、`pipeline-cache.md` | 仅设计未来接缝，不显示不存在的工作 |
| 无 module/plugin registry | `application.md`、`project-coding-overrides.md` | 禁止用 callback list 冒充插件架构 |
| `duct_platform` 明确承诺零渲染逻辑 | `docs/architecture/01-core/01-platform.md` | WIC/DirectWrite/Direct2D 不能直接塞入 `duct_platform`；建立独立 `duct_startup_presentation` target |
| 仓库没有 install/package resource staging | 全仓 `install(` / resource copy 搜索无结果 | S1 可定义 bootstrap loose bundle 和 repo-run gate，但不得宣称 packaged distribution 已闭合 |

### 3.1 第二轮审查发现与已修正项

| Severity | 原规格埋雷 | 真实证据/后果 | 本版修正 |
|---|---|---|---|
| P0 | transaction 只允许在 `EditorRenderPath::Create()` 期间借用，却要求第一次 `Tick()` 上报 UI/layout gate | `EnsureProductUiHostInitialized()` 与 `LoadLayoutIfNeeded()` 都在 `EditorRenderPath::Tick()`；接口不可达 | UI/layout 纳入 Application-owned first-frame umbrella gate；RenderPath 不跨 create 保存 transaction |
| P0 | Application 在 `RenderOneFrame()` 前开始最后的 first-present step，但 Tick 内又要开始排在它前面的 UI/layout step | 严格顺序状态机必然越序 | 合并为 `workspace.complete_startup_handoff`，由 Application 在帧边界单点拥有 |
| P0 | 先 show Workspace 再 present；大遮罩误把黑窗盖住，小型 UE 式 Splash 会直接暴露黑窗 | 当前 Workspace window 创建即显示；first-present 只在 render transaction 后可证 | S1-0 先证明 present-before-show；生产接口在证明后实现 |
| P0 | gate 表把 scene 直接放在整体 workspace-model 之前 | 真实 `EditorWorkbench::Initialize()` 是 reflection/serializer -> open scene -> document/controllers/actions/panels | 拆成 document services -> scene -> workspace model 三个真实 gate，不为保住固定数量而说谎 |
| P1 | 默认窗口占 88% 工作区，把 4K 资产尺寸当窗口尺寸 | UE 官方只定义 platform splash 能力，没有强制像素标准 | 首选 800 × 450 DIP；4K/100% 仍为 800 × 450 physical；资产分辨率只服务 DPI |
| P1 | 100-unit 权重和 98% cap 没有 owner 数据来源 | 当前代码没有耗时模型，权重只能拍脑袋 | 等价事实 gate + 可选 owner-local exact fraction；最终 gate 自然阻止提前 100% |
| P1 | platform 接收任意 text-slot vector，逐渐变成 mini UI renderer | UE 参考是初始化前冻结文字槽；platform 应是窄 presentation | 固定五个语义无关文字字段 + 固定 progress slot；无 element registry/callback |
| P1 | 承诺 shader/package/pipeline `x/y` | 当前 `ShaderLibrary::LoadFromPackageRoot()` 是单次调用，没有中性 progress contract | S1 只报 gate begin/end/detail；未来由真实 owner 提供 contract 后再加 local progress |
| P1 | `WS_EX_NOACTIVATE`、可移动、focus handoff 同时写死但没有交互证据 | 这些 Win32 行为可能互相冲突 | style/activation 由 S1-0 实测固定，不在 plan 中猜 |
| P1 | session/transaction/observer 共享所有权未画闭，容易形成 shared cycle | transaction 若同时拥有 observer，observer 又回持 transaction 会自环 | 独立 presentation observer 拥有 window，且不拥有 transaction；terminal 显式 release |

### 3.2 第三轮 hai-architecture 审查：痛点中心与决策

本轮采用 boundary/ownership、dependency direction、module depth、runtime lifecycle、interface
stability、error/recovery 六个 lens。痛点中心不是 Splash 的绘制技术，而是**证据语义被压扁**：
`Result<void>` 同时表示“Presented”和“已提交但未 Present”，RHI backend 自身也可能把
native 的 occluded/deferred status 压成 `RhiPresentedSubmission`，platform API 又用
`RevealPreparedFrame` 宣称它无法验证的渲染事实。两个错误抽象叠加后，最危险的失败不是崩溃，而是
Loading 提前消失并露出未准备窗口。

三种边界方案：

| 方案 | 结果 | 决策 |
|---|---|---|
| A. 保持当前 plan：`duct_platform` 内置 Direct2D Splash，`RenderOneFrame Ok` 后 reveal | 改动少，但违反 platform 零渲染合同，且会把 out-of-date 误判 Ready | 拒绝 |
| B. typed frame completion + honest Window visibility + 独立 `duct_startup_presentation` | Application 唯一判断 Present；platform 只知道 deferred/show；presentation target 隐藏 Win32/COM/2D 复杂度 | **采用** |
| C. 全部放进 `duct_editor_app` | 产品文案集中，但 Win32/COM/thread/backend 细节泄漏进 Editor composition，Linux 替换成本高 | 拒绝 |

红队攻击与蓝队防线：

- 红队：未来开发者看到 frame `Ok` 或 DXGI 的非失败 HRESULT 就手动 Ready。蓝队：
  native result -> RHI outcome -> `RenderFrameCompletion` 两层都强类型且 exhaustive，用
  out-of-date/occluded contract test 锁死；残余风险是未来新增 backend status 时必须让
  mapping 编译或测试失败。
- 红队：未来 UI 重做顺手把 Loading 迁回 DGUI/theme。蓝队：独立 target、bootstrap asset root 和 include
  checker 明确禁止依赖 editor UI；残余风险是产品 visual catalog 仍在 editor-app，这是有意的产品策略点。
- 红队：未来 preload provider 注册 callback 并绕开真实 owner。蓝队：扩展只允许 data-only gate segment；
  transaction 不执行 callback，真实 owner 必须在其真实调用点引用同一个 gate constant。

### 3.3 第四轮架构复审：新增闭环项

| Severity | 新发现 | 后果 | 本版决策 |
|---|---|---|---|
| P0 | Vulkan present-time out-of-date 当前被 `Result<void>::Ok()` 吞掉 | 上层即使改成 typed completion，仍会拿到假的 Presented 并提前关闭 Loading | backend-private `Present()` 先返回 typed disposition；`VK_ERROR_OUT_OF_DATE_KHR` 必须进入 RHI not-present outcome |
| P0 | Vulkan acquire-time out-of-date 从 `BeginFrame()` 作为 Err 上浮 | 正常 resize/recreate 可能被当 workspace startup failure 回 PM | RHI v3 batch 增加 typed per-target availability；无 GPU submission 的 unavailable 与 post-submit not-present 在 frame reason 中明确区分 |
| P0 | 原分段让 S1-C 使用 `Window::Show`，S1-D 才实现该接口 | 执行批次有前向依赖，无法逐批 build/test | S1-C 只落 native->RHI->frame typed completion 与 visible-window readiness；S1-D 落 Window/presentation；S1-E 才组合 deferred show handoff |
| P0 | native Splash 可能在 SDL 前创建首个 HWND，但 executable 没有 DPI manifest | CLI 与 PM 路径可能锁定不同 process DPI mode；后续调用无法可靠补救 | editor executable manifest 在进程启动时声明 Per-Monitor V2；lab 先验证 native/SDL 窗口，S1-D 再验证真实 PM/CLI/Splash/Workspace |
| P1 | 一处要求 Workbench 借用完整 transaction，另一处又禁止 Workbench API 出现该类型 | 真实 scene/document/model 三段 gate 没有可达接口，直接下传又泄漏 terminal authority | 只允许 editor-app creation context 中的 owner-scoped `StartupGateWriter`；禁止存储，也禁止向 DGUI/panel/layout/widget 下传 |
| P1 | 仅用安全边距缩放时，800 DIP 在低有效分辨率/高 DPI 屏上仍接近全屏 | 形式上不是 fullscreen，实际仍违背“小型 UE 式窗口” | 增加不超过目标 monitor usable work area 70% 的硬上限，保持 16:9 等比缩小 |
| P1 | hidden present 后的 reveal 可能触发 drawable/surface generation 变化 | pre-show Presented 可能不再对应用户最终看到的 surface | S1-0 必须证明选定 hidden/cloak reveal 机制 surface-stable；不稳定机制不得进入生产，不能靠小 Splash 遮黑窗 |
| P0 | 当前 Workbench 在 RHI/swapchain 创建后才恢复 persisted window placement | 首个 Present 可能成功在旧 framebuffer extent 上；随后 show 仍会闪 resize/旧帧 | `RenderFramePresented` 携实际 presented extent；initial resize settle + current framebuffer extent 相等后才允许 Show/Ready |

### 3.4 第五轮 hai-architecture 复审：交接协议与兼容性收口

| Severity | 新发现 | 后果 | 本版决策 |
|---|---|---|---|
| P0 | `RenderFramePresented` 要求“实际 extent”，但原设计没有规定该事实从哪里来 | Application 可能从 Window、layout 或 Present 后的 swapchain 查询拼出一个看似正确、实际不与该次 Present 绑定的尺寸 | primary `PresentedTarget` 原子携带 exact extent；app 映射到既有 `FramebufferExtent`，零尺寸直接 invariant Err |
| P0 | `Show()` 后只做一次同步 extent 比较，不能覆盖随后到达的 shown/resize/DPI event | Splash 可能在 reveal 事件尚未收敛时关闭，露出旧尺寸帧；而且 OS show 已发生后也不能谎称“visible transition 未发生” | deferred handoff 改为 hidden prepared Present -> Show request -> 至少一次后续 event-pump/resize settle -> post-show visible Present -> Ready；Show success 只证明请求被平台接受 |
| P0 | pre-ready Err 若先 `transaction.Fail()`、后析构 Application | terminal observer 会先关闭 Splash；若 Workspace 已 Show，用户会短暂看到失败窗口，随后才回 PM | RunEditor 先保存 gate/error并确定性销毁 Application/Workspace，Splash 继续覆盖启动上下文；再由唯一 owner 调用 Fail 关闭 presentation，最后 coordinator 重建 PM |
| P1 | `EditorWorkbench::Shutdown()` 当前无条件持久化 editor settings | first-Tick/show/post-show failure 的半初始化窗口或相机状态可能覆盖用户配置；“资源已清理”不等于“允许 commit” | 给 render-path shutdown 增加 application-neutral disposition；`StartupFailed` 走 Workbench `DiscardTransientState`，不写 settings/layout，正常 user exit 保持既有 persist 语义 |
| P0 | acquire unavailable 发生在 `BeginRenderFrame()` 与 `Tick()` 已经建立/finalize UI frame之后 | 直接返回 not-present 会遗留 lifecycle token、finalized UI frame 或未提交 frame slot；直接走现有 `AbortUnsubmitted()` 又会把正常 resize 变成 Err | 新增“无提交正常收口”分支，以 `ResizeRequired` abort/cancel lifecycle、discard finalized UI frame；只有 cleanup 失败才返回 Err，且 batch Inactive 时不得调用 `AbortPresentationBatch()` |
| P1 | session 可直接更新 project subject，而 observer 又按 transaction sequence 更新窗口 | 两个 producer 会重复/跳跃 sequence，latest-wins mailbox 可能丢掉真实 project name 或回放旧字段 | native window 只有 observer 一个 snapshot producer；session 只在主线程更新 observer 的产品模型，下一次 transaction emission 生成完整 snapshot，不直接调用 `StartupWindow::Update()` |
| P1 | frozen plan 的条件 gate 规则没有区分 Create 前已知能力和启动中才读到的 config/manifest | 未来 plugin/cache provider 可能在 transaction 已运行后修改 gate 数量，破坏单调进度和旧消费者 | plan shape 只取决于 Create 前已知的 product/platform/build capability；运行中发现的条件工作必须落入预先存在的 owner umbrella gate，永不修改当次 plan |
| P1 | 草案 final gate ID 使用 `workspace.present_initial_frame` | 实际 gate 已覆盖 lazy UI、两段 Present、Show 与 resize settle；一旦发布，过窄 ID 会把未来实现锁死在“一帧”假象 | 未发布阶段直接定名 `workspace.complete_startup_handoff`；不为草案旧名留 alias，发布后按 Gate identity 政策稳定 |
| P1 | `BeginPresentationBatch()` 返回 `Result<variant>` 后，旧式 `.IsOk()` 断言仍能编译 | call site 可能把 Inactive/primary-unavailable 当 acquired，强类型只停留在声明上 | 全仓迁移必须 unwrap + exhaustive visit；增加静态审计禁止只检查 outer Result，所有 mock/integration helper 同步升级 |
| P1 | 当前 game loop 在 render 前先路由普通 input/action 并推进 fixed simulation | deferred Workspace 在 Ready 前可能响应快捷键或推进世界；多次 out-of-date/occluded retry 会把“等待首帧”变成隐藏运行期 | startup readiness pending 时进入窄 pre-ready loop mode：只处理 quit/OS shutdown/resize/DPI 等 lifecycle event，不向 Editor/global Input 投递普通交互，不推进 fixed simulation；Ready 后清 timing residue 再进入正常 loop |
| P2 | runtime Create 若为校验 catalog 而解码 1x/2x/4x 全部图片 | Splash 自己会延迟出现并制造无意义启动 IO | repo 工具离线验证全 catalog；runtime 只解码并验证当前 monitor 选中的 tier，DPI/monitor 变化时才按需解码另一档，失败 sticky-report 后转 headless |

### 3.5 第六轮联合复审：与 M1 多窗口地基共用一次 RHI v3

新增 M1 后，原 S1 的“typed `BeginFrame` + 仍然隐含唯一 swapchain”会成为一次性过渡 API：
S1 刚升 v3，M1 马上必须再改 factory、attachment、resize、begin 与 submit。该路线会把同一个 public
contract 连续推翻两次，因此本轮直接收口：

| Severity | 新发现 | 后果 | 联合决策 |
|---|---|---|---|
| P0 | S1 草案的 RHI v3 仍以 implicit single swapchain 为中心 | M1 必须立即做 v4；所有 mock/FrameGraph/backend/Application 二次迁移 | S1-C 与 M1-B 原子落一个 multi-target-ready RHI v3；startup 使用 one-target batch |
| P0 | 当前任意 WindowClose/global resize 都是 singleton 语义 | 若在 Loading 实施中顺手打开 ImGui viewports，aux close/resize 会退出 app 或重建 primary | M1-A/C 在独立 owner 下修；S1 不启用 viewports |
| P0 | primary 最小化后当前 game loop 完全 skip render | future aux visible 时会冻结 detached tools | M1-C 改为“任一 eligible target 可渲染”；S1 readiness 仍只看 primary |
| P1 | aux GPU work 若独立 submit，会让现有 UI/FrameGraph retirement serial 失真 | primary retire 后可能提前释放仍被 aux draw 使用的 texture | 一帧一次 graphics submit/common progress；per-target Present 结果分开 |
| P1 | Loading 与 multi-window 都涉及原生窗口，容易被错误复用 | Loading 被塞入 SDL registry/RHI/ImGui，重新耦合主线程与 GPU | Loading 明确不属于 WindowId registry、ImGui viewport、PresentationTarget |
| P1 | future detached layout 可能直接持久化 runtime handles | SDL/ImGui/RHI generation 跨启动失效 | M1 禁止持久化 runtime handles；future UI 使用 stable product panel ID + versioned layout |

联合边界：

- 本规格仍只完成 primary startup transaction/readiness；
- M1 spec 拥有 Window registry、supplemental routing、ImGui PlatformIO 与 aux target lifecycle；
- S1-C 与 M1-B 可拆成小 commits，但最终必须作为一个 buildable RHI v3 migration gate；
- multi-viewports 默认 Disabled，future UI 只能在 S1 `Ready` 后 opt in；
- S1-0/M1-0 各证明自己的风险，不能用一份 lab 证据代替另一份产品边界。

## 4. 范围

### 4.1 必须交付

- 稳定 startup gate ID、冻结计划、真实 gate 进度、可选 owner-local 进度、状态转换和终态；
- observer 的完整所有权与线程规则；
- Application、Editor render path、当前 workspace model 和 present/show 的真实埋点；
- expected ProjectId 在 Application 自己的 project reload 后再核对；
- transaction-scoped pre-ready failure 回 PM，post-ready failure 保持 runtime fatal；process-bootstrap
  prerequisite failure 保持 top-level Err；
- Windows 原生 startup window，独立窗口线程、动态文字、动态进度、DPI 与多显示器定位；
- 独立 `duct_startup_presentation` target；`duct_platform` 保持无 Direct2D/WIC/DirectWrite；
- backend config -> Application -> Window surface intent -> RHI 的 Vulkan/D3D12 正式选择链；
- Workspace window 用户不可见创建、hidden prepared Present、show 后 visible Present 确认、ready 后
  focus handoff；
- Linux 显式 capability-unavailable 诊断与 headless progress；
- 单元、集成、手工视觉和失败回归证据；
- 对应 architecture/codebase-reality 文档更新。

### 4.2 明确非目标

- Project Manager 或 Workspace 的视觉/UI 改动；
- 为即将推翻的当前 Editor UI 建 facade、兼容层或稳定 layout/widget contract；
- DGUI、ImGui、editor widget/surface/panel 的 Loading 实现；
- 初始化全异步化、并行 module graph、取消/重试 UI；
- runtime shader 编译、磁盘 pipeline cache、全量 pipeline prewarm；
- Asset Database、import/cook、插件、source control、thumbnail 扫描；
- Linux X11/Wayland splash backend；
- 音频、物理、脚本等当前不存在系统的假阶段；
- 为了看动画而 `Sleep`、最短展示时长或人为限速。
- 为尚不存在的 IPC/plugin ABI、持久 telemetry schema 或旧/新 source API 双轨增加 compatibility shim。

## 5. 真实入口、状态机与 owner

### 5.1 端到端执行路径

```text
RunEditorBootstrap
  -> ResolveEditorBootstrap / PM loop
  -> ProjectManagerWorkspaceLaunchRequest
  -> EditorStartupSession::Create(product plan, visual spec)
  -> ResolveWorkspaceHandoff
  -> Application::Create(ApplicationDesc + expectedProjectId + shared StartupTransaction)
       -> load engine config
       -> resolve rendering.backend + WindowSurfaceIntent + RHIConfig
       -> app-owned stages
       -> RenderPathFactory(RenderPathCreateContext + owner-scoped StartupGateWriter)
             -> EditorRenderPath::Create
             -> ShaderLibrary / render runtime / Workbench stages
  -> Application::Run
       -> begin workspace.complete_startup_handoff
       -> RenderOneFrame loop until qualifying typed Presented
             -> first EditorRenderPath::Tick
                  -> lazy UI backend + layout work inside the umbrella gate
             -> Presented | NotPresented(reason)
       -> when deferred, reveal the already-presented Workspace through the S1-0-proven
          surface-stable Show(NoActivate) mechanism
       -> pump reveal events / settle resize / RenderOneFrame until post-show typed Presented
       -> complete gate + transaction.MarkReady()
       -> terminal callback closes/joins Splash
       -> activate Workspace window
  -> normal runtime
```

`EditorStartupSession` 在 handoff 前只使用通用 subject（例如 `Resolving project`）创建
presentation；manifest 验证成功后，在完成 `bootstrap.validate_workspace_request` gate 之前先更新
observer 的 owned product model，再由该 gate 的 completion snapshot 一次性发布真实 `Project.name`。
session 不直接向 native window 写第二条 sequence。不把 path stem 冒充 manifest 名称，更不让任何
显示名参与 ProjectId 身份判断。

Workspace transaction 之前仍有一个更窄的 **process-bootstrap prerequisite**：OS 加载 editor manifest、
命令行/preview flag 组合合法，以及 `ResolveEditorProductResourceRoot()` 能找到 PM 与 bootstrap loose
bundle 共用的 engine resource root。这些步骤发生在任何 Workspace request/session 之前；失败时连 PM 或
Splash 的 required assets 都没有可信根，因此保持 top-level `RunEditorBootstrap Err`，不得伪造 gate 或
承诺回 PM。进入 session 后，`app.resolve_engine_resources` 是 Application 对运行期 engine root 的再次
验证，不是把前置 bootstrap error 重复包装成项目错误。

CLI 直接传 `.ductproj` 时跳过首次 PM UI，但必须建立同一种 `EditorStartupSession`、gate plan 和
expected ProjectId。沿用当前产品语义，它发生 pre-ready failure 时也进入 PM 并显示 startup
error；只是没有 recent/create origin，因此不得伪造 `ProjectManagerWorkspaceLaunchRecovery`。

### 5.2 状态机

```text
Create(validated, frozen plan)
  -> Planned
  -> Running
       -> GateRunning
       -> GateSucceeded | GateRecovered
       -> next GateRunning
  -> Ready

Planned | Running | GateRunning
  -> Failed(active gate id + Error)

Planned | Running | GateRunning
  -> Aborted(quit before Ready)
```

硬不变量：

1. plan 由 `Create()` 验证并冻结；空 ID、重复 ID 或空计划是 Err，创建后无修改 API。
2. gate 只能按计划顺序开始；同一时刻最多一个 active gate。
3. sequence 严格递增；observer 只应用更新的 sequence，旧 snapshot 丢弃。
4. gate-local progress 只有真实 owner 能证明总量时才允许，且满足 `completed <= total`、`total > 0`。
5. 总进度按完成 gate 数计算并保持单调；最终 gate 包含 Immediate policy 的 qualifying Present，或
   deferred policy 的 prepared Present + required Show + visible Present，完成后才能到 100% 并发送
   `Ready`，不设 98% 魔法上限。
6. `Recovered` 必须携 diagnostic reason，并把该 gate 计为已处理；S1 不提供无真实用例的
   `Skipped`，不适用的条件 gate 在 `Create()` 前就不进 plan。
7. `Failed` 保留失败前最后进度与 active gate；不得假装把失败 gate 填满。
8. `Ready`、`Failed`、`Aborted` 互斥且只能发生一次；终态后的任何上报返回明确 Err。
9. `MarkReady()` 仅在全部 gate 已处理、无 active gate 且最终 gate 为 Succeeded/Recovered 后允许；
   否则返回 Err。
10. bootstrap/session/Application 通过 `shared_ptr<StartupTransaction>` 显式共享跨 startup handoff 生命周期；
    下层 RenderPath/Workbench 只在 create 调用栈中接收 editor segment 的窄 writer；
    `Ready`/`Failed`/`Aborted` 后 Application 立即释放 transaction 引用；session 可保留 terminal record 到
    `RunEditor()` 返回，但 transaction 已解绑 observer/native resource。
11. observer/presentation 自身失败不能改变真实 startup transaction；调用方显式记录 warning 后
    降级为 headless progress，不能 silent fallback。

## 6. 最终依赖架构

`A -> B` 表示 A 依赖 B：

```text
duct_editor_app startup composition
  -> duct_application startup contract
  -> duct_platform Window visibility/surface-intent contract
  -> duct_startup_presentation
  -> core config / ProjectId / VersionString

duct_application
  -> duct_platform Window visibility contract
  -> existing engine subsystems

duct_startup_presentation
  -> duct_core
  -> Win32 + WIC + DirectWrite + Direct2D (PRIVATE, Windows only)
```

禁止方向：

- `duct_platform` 不依赖 editor-app、application、ui-runtime、DGUI 或 ImGui；
- `duct_platform` 不链接 WIC/DirectWrite/Direct2D，也不接受产品 layout/style；
- `duct_startup_presentation` 不依赖 `duct_platform` 的 SDL lifetime、application、editor UI 或 RHI；
- `duct_application` 不硬编码 Duct Editor 文案/几何/颜色；
- transaction 不进入长寿命 `EngineContext`；
- render-path adapter 不接管 shader/pipeline 策略；它只把 creation-scoped、owner-segment writer 传给真实 owner；
- engine/resource/runtime 不依赖 startup presentation；
- 任何 production target 不依赖 `labs/`。

## 7. Startup transaction contract

### 7.1 目标文件与类型

新增：

- `engine/application/startup_transaction.h`
- `engine/application/startup_transaction.cpp`

`StartupProgressReporter` 这个名字不足以表达它实际拥有的 plan、gate state、terminal 和 observer
lifetime；本轮改为深模块 `StartupTransaction`。public contract 至少包含以下语义；具体 spelling 可按
代码风格微调，但所有权、强类型身份和状态机不得改变：

```cpp
namespace duct::app {

class StartupGateId final {
  public:
    static auto Parse(std::string_view text) -> Result<StartupGateId>;
    [[nodiscard]] auto Value() const noexcept -> std::string_view;
    auto operator==(const StartupGateId&) const noexcept -> bool = default;
  private:
    std::string value_;
};

struct StartupGateSpec {
    StartupGateId id; // no label: product localization does not belong to Application
};

enum class StartupTransactionState : std::uint8_t {
    Planned,
    Running,
    Ready,
    Failed,
    Aborted,
};

enum class StartupAbortReason : std::uint8_t {
    UserQuit,
    OperatingSystemShutdown,
};

struct StartupGateProgress {
    std::uint64_t completed;
    std::uint64_t total;
};

struct StartupActiveGateSnapshot {
    StartupGateId id;
    std::string detail;
    std::optional<StartupGateProgress> localProgress;
};

struct StartupProgressSnapshot {
    std::uint64_t sequence; // session-local; first transaction emission is 1
    StartupTransactionState transactionState;
    std::uint32_t completedGates;
    std::uint32_t totalGates;
    std::optional<StartupActiveGateSnapshot> activeGate;
};

class IStartupProgressObserver {
  public:
    virtual ~IStartupProgressObserver() = default;
    virtual auto OnStartupProgress(const StartupProgressSnapshot& snapshot) -> Result<void> = 0;
    virtual auto OnStartupTerminal(const StartupProgressSnapshot& finalSnapshot) -> Result<void> = 0;
};

class StartupTransaction;

class StartupGateWriter final {
  public:
    StartupGateWriter(StartupGateWriter&&) noexcept = default;
    auto operator=(StartupGateWriter&&) noexcept -> StartupGateWriter& = default;
    StartupGateWriter(const StartupGateWriter&) = delete;
    auto operator=(const StartupGateWriter&) -> StartupGateWriter& = delete;

    auto BeginGate(const StartupGateId& id, std::string_view detail = {}) -> Result<void>;
    auto UpdateGateDetail(std::string_view detail) -> Result<void>;
    auto UpdateGate(StartupGateProgress progress, std::string_view detail = {}) -> Result<void>;
    auto CompleteGate() -> Result<void>;
    auto RecoverGate(const Error& diagnostic) -> Result<void>;

  private:
    friend class StartupTransaction;
    StartupGateWriter() = default;
};

class StartupTransaction final {
  public:
    static auto Create(std::vector<StartupGateSpec> plan,
                       std::shared_ptr<IStartupProgressObserver> observer)
        -> Result<std::shared_ptr<StartupTransaction>>;
    auto CreateGateWriter(std::span<const StartupGateSpec> orderedOwnerSegment)
        -> Result<StartupGateWriter>;
    auto Fail(const Error& cause) -> Result<void>;
    auto Abort(StartupAbortReason reason, std::string_view detail = {}) -> Result<void>;
    auto MarkReady() -> Result<void>;
    [[nodiscard]] auto State() const noexcept -> StartupTransactionState;
    [[nodiscard]] auto ActiveGateId() const -> std::optional<StartupGateId>;
    auto TakeObserverFailure() -> std::optional<Error>;
};

} // namespace duct::app
```

`StartupTransaction` 不是全局服务，也不进入 `EngineContext`。`EditorStartupSession` 与 `Application`
通过 `shared_ptr` 显式共享它，原因仅是 transaction 必须跨越 `Application::Create()` 到真实首帧
Present；Application 在 `Ready`/`Failed`/`Aborted` 后立即 reset。Transaction 独占强引用
`EditorStartupPresentationObserver`；session 只保留一个用于 manifest 名称更新的 weak product-model
control。该 control 只能在主线程修改 observer 的 owned subject/model，不能直接调用
`StartupWindow::Update()` 或分配 sequence；下一次 transaction emission 由 observer 合成完整 visual
snapshot。Observer 拥有 `StartupWindow`，但不反向拥有 session/transaction；terminal 时
transaction detach observer，因此即使 session 为返回 outcome 保留 terminal transaction，也不会保留
thread/COM/HWND。`RenderPathCreateContext` 只 move 一个 owner-scoped writer；`EditorRenderPath`/Workbench
不取得完整 transaction，也不得存储 writer。
所有 snapshot 字符串和 ID 必须是 owned copy，不能让 presentation thread 持有调用栈 `string_view`。

`StartupGateWriter` 是 transaction 为一个**已经进入 frozen plan 的连续 owner segment**签发的
move-only、非 owning capability，不是第二个状态机：

- `CreateGateWriter()` 必须验证传入 segment 与 frozen plan 中的 ID、顺序和连续范围完全一致；空 segment、
  不属于 plan、重叠签发或重复签发都是 `Err`；
- 每次 writer mutation 都同时验证 capability token、当前/下一 gate 仍属于该 segment，并继续服从 transaction
  的全局顺序；segment 已处理完或全局 active gate 属于其他 segment 时必须返回 `Err`，不能越界操作；
- writer 只暴露 begin/detail/local-progress/complete/recover，没有 `Fail()`、`Abort()`、`MarkReady()`、
  observer failure 或 transaction state 权限；唯一 terminal authority 仍属于 session/Application；
- writer 内部必须使用可安全失效的 weak control（例如 `weak_ptr` control block + segment token），不能只存
  raw pointer/reference；它在静止时不延长 transaction、observer、线程或 HWND 生命周期，transaction 终态或
  销毁后继续调用必须返回显式 invalid-state `Err`，不能产生悬空访问；
- writer 仍只允许 editor bootstrap/Application 的同一主线程上的同步真实 owner 调用；它不执行 work、
  不保存 callback，也不把 transaction 变成 multi-producer task framework；
- creation owner 可以在同步 create/initialize 调用栈内把 writer 引用继续传给同一 editor-owned segment 的
  子步骤，但不得把 writer 存入 RenderPath runtime、Workbench 成员、DGUI、panel/layout/widget 或 frame API。

因此，Application/bootstrap composition 持有完整 transaction 并签发窄 writer；RenderPath/Workbench
从未取得完整 `StartupTransaction` 权限。即使未来实现错误地让 writer 逃逸，它也不能保活 startup native
resource 或越权 terminalize；source-boundary review 仍必须把这种逃逸当作实现缺陷。

首版签发拓扑固定为四个互不重叠 segment，不能因为都在主线程就合并权限：

1. bootstrap 持有 gate 1 writer，只覆盖 workspace request validation；
2. Application create 持有 gates 2-12 writer，只覆盖自身同步创建；
3. Application 把 gates 13-17 writer move 给 `RenderPathCreateContext`，factory 成功返回前必须耗尽；
4. Application 持有 gate 18 writer，且**只有这个 writer**可存入 Application-private pre-ready readiness state，
   用于跨多帧 present/show/retry；它不进入 `EngineContext`、RenderPath、Workbench 或 UI/frame context，并在
   `Ready`/`Failed`/`Aborted` 时与 transaction 引用一起 reset。

Application-private handoff writer 是状态机 owner 自己的跨帧 capability，不属于 lower-owner escape；其余三个
creation writer 均不得越过各自同步 owner boundary。

`observer == nullptr` 是合法的 headless transaction：Linux capability unavailable 或 native Create
failure 时，gate 状态机仍完整运行。null observer 不是错误，也不产生假 gate；presentation
diagnostic 由 session 单独记录。用户提前关闭 presentation 后，observer 自行转为 closed/headless，
后续 Update 不再反复制造错误。

为解决“native window 需要 initial snapshot，而 transaction 尚未创建”的引导顺序，product visual
bootstrap snapshot 固定使用 sequence 0；`StartupTransaction::Create()` 的首个 Planned snapshot 固定从 1
开始，之后每次可见状态变化严格递增。Observer 原样把 transaction sequence 映射到 presentation，不能
自行重编号；subject 等产品模型修改必须先发生，再由紧邻的 transaction gate emission 带着新 sequence
一次性发布。latest-wins mailbox 因此既不会把第一条真实 transaction snapshot 当成重复值丢掉，也没有
第二个 visual sequence producer。

observer failure policy：transaction 保存第一次 observer error、解绑 observer、继续验证自身状态；真实
startup gate 不因 splash 绘制失败而失败。调用方通过 `TakeObserverFailure()` 读取并记录 diagnostic。
普通 `OnStartupProgress()` 必须快速，只复制 snapshot 到 latest-wins mailbox；只有一次性的
`OnStartupTerminal()` 允许同步 `Close()`/join presentation。terminal callback 结束后 transaction 立即
detach observer，任何 observer 都不能回调 engine/application。

transaction 与其签发的 writers 都属于 editor bootstrap/Application 共用的主线程，不做 multi-producer
锁模型；S1 的 writer begin/detail/progress/complete/recover 和 transaction fail/abort/ready 都在真实同步
调用路径上发生。未来 worker 产出的进度必须先汇总回真实 owner/main thread，再调用对应 writer，不得让
任意后台线程直接写 state machine。

transaction invariant error（plan 越序、重复 terminal、非法 fraction）是产品代码缺陷，必须中止当前
startup 并保留原始 operation error 作为 cause，不得当 warning 吞掉。
`ApplicationDesc::startupTransaction` 默认 null；runtime-app/PM 等非 Workspace 产品路径不构造假 gate。

终态归属只有两个连续的 authority，禁止里外双重 `Fail()`：

| 区间 | 唯一 terminal owner | 政策 |
|---|---|---|
| session 建立到 handoff 完成 | bootstrap coordinator | handoff Err -> `Fail`，quit -> `Abort` |
| `RunEditor()` / Application 创建与运行 | `RunEditor()` 与 Application 的明确分工 | Application 内部只在它独有的 startup-handoff 边界 `MarkReady`/`Abort`；其他 Err 原样返回，由 `RunEditor()` 检查 pre-ready 状态后只 `Fail` 一次 |

`Fail()` 要求当前存在 active gate；所有 transaction 建立后的 pre-ready 可失败操作都必须
在对应 gate 中执行。若错误发生在 gate 之外，它是 product invariant `Err`，不伪造一个
fallback gate ID。

### 7.2 进度计算

设冻结计划共 `N` 个 gate，已完成 `C` 个；当前 gate 若由真实 owner 提供精确局部进度则为
`x / n`，否则局部值为 0：

```text
local = x / n when exact owner-local total exists, otherwise 0
raw = (C + local) / N
visible = max(previousVisible, raw)
```

最终 gate 是 `workspace.complete_startup_handoff`，所以 Immediate policy 的 qualifying Presented，或
deferred policy 的 prepared Presented + Show + visible Presented 成功前天然只能停在 `(N - 1) / N`，
无需 98% 魔法 cap。实现使用整数/有界有理数保存中间值，
绘制时才转浮点，避免累计误差和 NaN。

如果 gate 没有可证实的 `x/n`，进度停在该 gate 起点；presentation 可在**当前尚未获得的一个 gate
区间内**播放低亮活动光，但不得修改事实 fill。进度表示“required gates 已完成覆盖度”，不承诺 ETA，
也不保证不同 build/plan 之间的百分比可比较。

### 7.3 Gate identity、产品文案与唯一构造点

- ID 格式固定为 ASCII lower-snake dotted namespace，至少两段且不超过 96 bytes；
  `StartupGateId::Parse` 统一验证，禁止裸字符串在 begin/plan 两处各写一遍；
- 每个真实 owner 定义具名 gate constants 和只读 ordered span；实际执行点与 plan builder 引用同一个
  constant，避免 ID/顺序的双份字符串事实；
- `ApplicationCreateStartupGates()` 由 `duct_application` 返回 project load 到 GPU runtime 的 app-owned
  specs；`ApplicationStartupHandoffGate()` 返回唯一 readiness umbrella spec；
- `EditorRenderPathStartupGates()` 由 `duct_editor_app` 返回 shader 到当前 workspace model 创建期 specs；
  stable ID 不使用 `Workbench`/DGUI/layout 类名；
- `BuildEditorProductStartupPlan()` 在 bootstrap composition 中按
  `bootstrap validate -> application create -> editor render create -> startup handoff`
  的真实顺序拼接；真正冻结点是 `StartupTransaction::Create()`；
- `EditorStartupTextCatalog` 在 `duct_editor_app` 显式映射每个 gate ID 到用户文案，并在 session Create 时
  验证对冻结 plan 全覆盖；Application snapshot 不携 fallback label，不把英文或 localization policy 下沉；
- 新 owner 只能在 transaction `Create()` **之前**贡献 data-only ordered segment，并在同一
  patch 添加真实执行点、产品文案映射和 order test；不提供 global static registration、
  execution callback injection 或运行时重排。若 provider 只能在运行中被发现，必须在
  事先存在的 owner umbrella gate 内用 detail/local progress 表达，不修改当次 plan。

### 7.4 向后兼容政策

1. **Source/ABI：** S1 尚未发布，仓库内消费者一次性迁移到新 contract；不保留旧 factory signature、
   typedef alias 或双写 shim。静态库没有对外 plugin ABI 承诺。
2. **Gate identity：** S1 发布后 ID 不改名、不复用；语义实质改变时新增 ID。删除的 ID 留在诊断目录，
   不让旧日志失去解释。显示文案、语言和视觉可独立变化。
3. **Plan shape：** 新真实 required owner 可在新版本追加/插入 gate，因此 `N` 和百分比
   只在单次 frozen plan 内有意义；消费者只能依 ID/terminal，不得依“第 13 个 gate”
   或固定 18。`sequence` 也是 session-local，不是跨启动的 global serial。Create 前已知的
   product/platform/build capability 可以选择 plan shape；项目 manifest、engine config 或运行时发现结果
   不能修改已冻结 plan，只能在预先存在的 owner umbrella gate 内表达。
4. **Serialization：** `StartupProgressSnapshot` 是 in-process DTO，不持久化、不加虚假 schemaVersion。
   未来 IPC/telemetry 必须新增 versioned wire DTO + adapter，不能直接序列化该 C++ 类型。
5. **Future providers：** 当前没有 plugin/module registry，不预留 callback ABI。未来只有在
   `StartupTransaction::Create()` 之前已知的 product capability 才能贡献 data-only gate segment；
   对应真实 owner 只接收其精确 segment 的 `StartupGateWriter`，不接收 transaction。project/plugin 运行中
   发现的工作进入预先声明的 owner umbrella gate。Transaction 永远不执行 provider work。
6. **Presentation：** Editor UI 重做只替换 `EditorStartupTextCatalog`/visual spec 或 workspace 内部实现；
   `StartupTransaction`、typed Present boundary 和 `duct_startup_presentation` 不依赖 DGUI/Workbench。
7. **Config/persistence：** `[rendering] backend` 是 additive 字段；旧配置缺字段继续得到 Vulkan，未知值
   fail closed。S1 不修改 `.ductproj`、scene、layout 或其他持久格式，也不把 startup snapshot 写盘。
8. **RHI source migration：** S1-C 与 M1-B 一次把 v2 的 implicit single-swapchain
   `BeginFrame/OnFramebufferResize/GetSwapchain/SubmitAndPresent` 迁移到 RHI v3 explicit
   `PresentationTargetHandle` + `BeginPresentationBatch` + per-target submit outcome。不保留旧
   signature、implicit `Swapchain` attachment、双 variant 或 alias。S1 primary-only frame 是一个
   one-target batch；acquire-time unavailable 与 post-submit not-present 都从该 primary target 的强类型
   outcome 映射，不再借 Err/Ok 猜测。
   这是一次 public RHI contract 变更，因此 `kRhiApiVersion` 从 2 升到 3，并同步 version
   test/architecture doc；不能先落一个单-target v3 后再由 M1 升 v4。迁移完成门还包括全仓不存在把
   `BeginPresentationBatch().IsOk()` 或“outer Result 成功”直接当作 primary acquired 的调用点；每个调用者
   都必须 unwrap 并 exhaustive 消费 target outcome。
9. **Multi-window activation：** M1 public capability 默认 Disabled，当前 Editor/PM/runtime 行为不变。
    future Editor UI 若要启用，必须在 Application 创建 Platform 时先选择
    `PointerRoutingPolicy::CrossWindowDrag`，但只能在 S1 `Ready`、Splash 关闭和 timing reset 后
    Required-enable ImGui viewport flags；creation-time pointer policy 本身不创建 aux。Loading window 永不
    进入 Platform Window registry、ImGui viewport 或 RHI presentation target。

## 8. S1 gate 目录与失败政策

S1 首版产品计划含 18 个等价事实 gate，不为耗时、复杂度或“看起来更顺”分配拍脑袋权重。18 不是
公共常量；消费者只能读取 snapshot 的 `totalGates` 和 stable ID：

| 顺序 | Stable ID | Owner / 真实工作 | 成功/恢复/失败政策 | 用户文案 |
|---:|---|---|---|---|
| 1 | `bootstrap.validate_workspace_request` | bootstrap：canonical candidate、manifest、ProjectId | 任一不一致 fatal；进入 PM startup error | `Validating project request` |
| 2 | `app.load_project_snapshot` | Application 自己重新加载 project | parse/path/id mismatch fatal | `Loading project manifest` |
| 3 | `app.load_engine_config` | engine config | project mode required，失败 fatal | `Loading engine configuration` |
| 4 | `app.resolve_engine_resources` | product resource root / engine assets root | required 缺失 fatal | `Resolving engine resources` |
| 5 | `app.initialize_profiler` | profiler init | failure -> diagnosed `Recovered`，保持当前可降级语义 | `Initializing diagnostics` |
| 6 | `app.initialize_platform` | SDL/platform service | fatal | `Initializing platform services` |
| 7 | `app.create_workspace_window` | hidden/cloaked Workspace window | fatal | `Creating workspace window` |
| 8 | `app.create_rhi_device` | selected backend/device + primary presentation target prerequisites | fatal | `Initializing render device` |
| 9 | `app.mount_engine_resources` | `/engine` mount + required builtin registration | required 失败 fatal | `Mounting engine resources` |
| 10 | `app.mount_project_content` | `/project` content mount | required 失败 fatal | `Mounting project content` |
| 11 | `app.initialize_runtime_services` | jobs、registries、scene/simulation 等现有 required 服务 | fatal | `Starting runtime services` |
| 12 | `app.create_gpu_runtime` | GPU runtime | fatal | `Creating GPU runtime` |
| 13 | `editor.load_shader_packages` | package、bytecode、reflection/variant 校验 | required package/variant fatal | `Loading shader packages` |
| 14 | `editor.create_render_runtime` | modules、required pipelines、forward runtime、grid/lifecycle | required first-frame resource fatal | `Creating render pipelines` |
| 15 | `editor.initialize_document_services` | Workbench 真实前置：reflection context + scene serializer | fatal | `Initializing document services` |
| 16 | `editor.open_startup_scene` | configured scene read/open | missing -> `Recovered` 新建未保存；现存损坏 -> fatal | `Opening startup scene` |
| 17 | `editor.initialize_workspace_model` | scene 之后的 document registry/controller/actions/panels/settings/chrome；未来可由新 Editor model 替换 | fatal | `Initializing editor workspace` |
| 18 | `workspace.complete_startup_handoff` | first Tick 的 UI backend/layout + render transaction；Windows deferred policy 下完成 hidden prepared Present -> show -> post-show visible Present | required error fatal；out-of-date/deferred 保持 gate Running 并重试；layout missing/corrupt 只保留当前 owner 的明确 diagnostic，不伪造 gate-level Recovered；Immediate policy 的 typed Presented，或 deferred policy 的 visible-confirmed Presented -> Ready | `Preparing workspace` |

S1 不承诺 shader package、pipeline descriptor 或 builtin registration 的 `x/y`，因为当前真实调用点没有
一条不污染下层 owner 的可用 progress contract。S1 只报告 gate begin/end 和可证明的当前对象名；未来
对应 owner 暴露中性的精确统计 contract 后，才能为该 gate 增加 local progress。不能预先知道总量的
操作只更新 detail，不造 `42 / 192`。

## 9. Project identity 与失败回 PM

### 9.1 关闭 ProjectId 时间窗

先把 PM request 与 CLI path 归一化为 internal `EditorWorkspaceLaunchCandidate`：路径始终存在，PM
request 携 expected ProjectId 与 recent/create origin，CLI candidate 初始没有 expected ID。启动
session 在验证 candidate **之前**创建，随后 handoff load 得到 validated ProjectId。该 ID 必须继续进入：

```text
EditorWorkspaceLaunchCandidate / validated handoff
  -> EditorLaunchDesc.expectedProjectId
  -> ApplicationDesc.expectedProjectId
  -> Application-owned LoadProject result comparison
```

Application 仍拥有自己的 project snapshot，不接收悬空 config 引用。如果在 bootstrap 校验后
manifest 被替换且 ID 改变，`app.load_project_snapshot` 必须返回 identity mismatch；不得悄悄打开
另一项目。CLI candidate 在同一个 `bootstrap.validate_workspace_request` 阶段首次加载得到 ID，再走
同一 expected-ID contract。`ResolveEditorBootstrap` 只做启动模式/参数路由；不得在 session 建立前
悄悄完成项目 IO。

### 9.2 Typed run outcome

`RunEditor` 改为返回：

```cpp
struct EditorWorkspaceUserExit {};

struct EditorWorkspaceStartupFailed {
    app::StartupGateId gateId;
    Error failure;
};

using EditorWorkspaceRunOutcome =
    std::variant<EditorWorkspaceUserExit, EditorWorkspaceStartupFailed>;

auto RunEditor(const EditorLaunchDesc&) -> Result<EditorWorkspaceRunOutcome>;
```

语义：

- `Ready` 前的 app/editor/present/show error 转为 `Ok(EditorWorkspaceStartupFailed{...})`，因为它是
  coordinator 可处理的产品状态转换；原始 `Error` 完整保留；
- coordinator 对 PM-origin failure 构造既有 `ProjectManagerStartupError` 与
  `ProjectManagerWorkspaceLaunchRecovery`，销毁 startup session，再进入 PM loop；
- direct CLI-origin failure 构造 `ProjectManagerStartupError` 并进入 PM，但不伪造 recent/create
  recovery origin；
- startup error detail 保留稳定 gate ID 与原始 formatted `Error`，不要求改动 PM 视觉结构；
- `Ready` 后的 `Application::Run()` error 保持外层 `Err`，不回 PM；
- 正常关闭为 `Ok(EditorWorkspaceUserExit{})`；如果 OS Quit/Workspace close 在 Ready 前到达，先把
  transaction 终态设为 `Aborted`、关闭 presentation，再返回同一个 user-exit outcome，不构造 startup
  failure，也不重新打开 PM；
- `Application::Run()` 返回 `Ok` 但 transaction 既非 Ready 也非显式 Aborted 是 invariant failure，不能
  被解释成普通退出。

`RunEditor()` 是 Application create/run 区间的唯一 failure terminalizer：它在返回的 Err 发生时
先读取 transaction state/active gate；只有 pre-ready 才调用一次 `Fail()` 并构造 typed outcome。
Application/RenderPath/Workbench 的创建 helper 只报告 begin/complete/recover 并原样向上返 Err，
不在每层各自 terminalize。

pre-ready Err 的资源/视觉顺序必须固定：先把 active gate ID 与 root Error 拷贝/移出；如果 Application 已
构造，则在一个内层 scope 或显式 shutdown 后确定性销毁 Workspace window/RHI/render path，同时保持
transaction/session/StartupWindow 存活；Application 析构完成后才调用唯一一次 `Fail(root)`，让 terminal
observer 关闭 Splash；coordinator 收到 `EditorWorkspaceStartupFailed` 后才创建新的 PM Application。Create
阶段若从未返回 Application，则依赖既有局部 RAII 清理完成后直接进入同一 Fail 步骤。不得先关 Splash、
再销毁一个已 Show 的失败 Workspace。

销毁还必须区分 cleanup 与 commit。`IRenderPath::Shutdown` 一次性迁移到带
`RenderPathShutdownDisposition::{NormalExit, StartupFailed, RuntimeFailure}` 的中性 context；Application 在
run/creation owner 处记录唯一 disposition，不让 Editor 猜 transaction 状态。`EditorRenderPath` 仅把
`StartupFailed` 映射为 `EditorWorkbenchShutdownPolicy::DiscardTransientState`，此路径禁止写
`editor_settings.toml`、layout 或其他用户持久状态；`NormalExit` 保持现有 persist 行为，`RuntimeFailure`
是否 persist 也保持当前行为，不借 S1 扩大策略。Workbench 不接触 `StartupTransaction` 类型。

不得用 `bool reachedReady` + 可空 error 制造非法状态。

## 10. Creation-scoped RenderPath 接口

`ApplicationDesc` 接收 `std::shared_ptr<StartupTransaction>`，Application 只持有到 startup terminal。
不得把 transaction 塞进 `EngineContext` 或传给 RenderPath/Workbench；下层只接收 owner-scoped
`StartupGateWriter`，也不得让 `EditorRenderPath` 在正常 runtime 保存 writer。

将现有 factory 参数收敛为 creation-scoped context：

```cpp
struct RenderPathCreateContext {
    EngineContext& engine;
    std::string_view shaderDirectory;
    std::optional<StartupGateWriter> startupGates; // move-only capability; create call only
};

using RenderPathFactory =
    std::function<Result<RenderPathRuntimeContract>(RenderPathCreateContext)>;
```

- built-in `CreateRenderPath`、`ResolveRenderPath` 和 editor factory 同步迁移；
- bootstrap composition 从 frozen `EditorRenderPathStartupGates()` segment 签发 writer，并 move 进
  `RenderPathCreateContext`；非 Workspace/built-in 路径保持 `std::nullopt`，不构造假 capability；
- `EditorRenderPath::Create` 只在当前同步调用栈消费 writer，可把 writer 引用继续传给
  `EditorWorkbench::Create/Initialize`，以覆盖 document services -> scene -> workspace model 的真实内部
  顺序；Workbench 不 include/接收 `StartupTransaction`，所有 create/initialize 函数返回前不得存储 writer，
  也不得继续下传给 DGUI、panel、layout、widget 或 frame-time 对象；
- factory 返回成功前，Application 必须验证 editor segment 已全部 Succeeded/Recovered、无 active gate；
  未耗尽 segment 是 product invariant `Err`。因此即使错误实现让 writer 逃逸，后续调用也没有可操作 gate；
- shader/render runtime gate 的 begin/end 留在 `EditorRenderPath::Create` 对真实 owner 调用的边界；
  S1 不把 writer/transaction 下传进 `shader_system` 或 pipeline owner，也不伪造包/descriptor 子进度；
- contract tests 必须覆盖 null/empty custom path、segment 越界/重叠签发失败、writer 无 terminal surface、
  terminal/expired writer fail-closed 且不保活 observer；source audit 证明 RenderPath runtime/Workbench members、
  DGUI、panel/layout/widget 与 frame API 不存储 writer 或引用 `StartupTransaction`。

## 11. First-present readiness 与主窗口交接

### 11.1 唯一 readiness 边界

`workspace.complete_startup_handoff` 由 Application frame driver 拥有。它覆盖 lazy UI backend/layout、
`Prepare`、RHI render、`PresentRenderFrame()` 和 Window visibility handoff。Immediate policy 的完成证据是
一帧与当前 framebuffer 匹配的 typed Presented；Windows deferred policy 的完成证据更严格：hidden
prepared Presented、成功 Show、至少一次后续 event-pump/resize settle，再有一帧与当前 framebuffer
匹配的 post-show Presented。这里禁止从 `Result<void>::IsOk()` 推断 Present：当前 transaction 对
swapchain out-of-date 明确 retire 后返回 Ok，且 `PresentRenderFrame()` 根本不会被调用；反过来，Vulkan
acquire-time out-of-date 又从 `BeginFrame()` 作为 Err 上浮。S1 必须把这两种正常可恢复条件都变成带发生
阶段的 not-present fact。

先把内部 frame contract 改为带原因的 closed variant；不要再用无 payload enum 丢掉诊断事实：

```cpp
enum class FrameNotPresentedReason : std::uint8_t {
    PresentationUnavailableBeforeSubmission,
    PresentationOutOfDateAfterSubmission,
    PresentationOccludedAfterSubmission,
    PresentationSurfaceLost,
    PresentationStillDrawing,
};

struct RenderFramePresented {
    app::FramebufferExtent presentedExtent; // reuse window_resize_coordinator.h type
};
struct RenderFrameNotPresented {
    FrameNotPresentedReason reason;
};
struct RenderFrameNoRenderDevice {}; // valid only for non-rendering products

using RenderFrameCompletion =
    std::variant<RenderFramePresented,
                 RenderFrameNotPresented,
                 RenderFrameNoRenderDevice>;

auto RenderFrameTransaction::Run() -> Result<RenderFrameCompletion>;
auto product_render_runtime::RenderOneFrame(Application&) -> Result<RenderFrameCompletion>;
```

RHI v3 同时解决 S1 的诚实 readiness 与 M1 的 multi-target foundation。完整 public contract 由
M1 executable spec §8 定义；S1 的使用方式固定为：

```text
primary Window
  -> primary PresentationTargetHandle
  -> BeginPresentationBatch([primary])
       -> Inactive(primary unavailable)
       -> Active(primary acquired + exact target info)
  -> explicit primary presentation attachment
  -> SubmitAndPresent
       -> common GPU progress
       -> exactly one primary target outcome
```

`BeginPresentationBatch([primary])` 返回 outer `Result<BeginPresentationBatchOutcome>`：

- `PresentationBatchInactive` 的硬后置条件是 RHI 没有 active batch/frame，上层不得调用
  `AbortPresentationBatch`；
- `PresentationBatchActive` 必须 exactly-once Abort 或 Submit；
- primary target-local acquire failure 不是 unavailable；在任何 sibling cleanup 后按原始 Error 让 startup
  fail。S1 pre-ready 没有 sibling，但 contract 与 M1 保持一致；
- outer Err 才表示不能按普通 unavailable 继续；
- S1 pre-ready multi-viewports Disabled，因此 request set 只能有 primary，aux 不参与 Loading readiness。

当 primary unavailable 时，`RenderFrameTransaction` 已执行 `BeginRenderFrame()` 与 `path.Tick()`；
它必须走单独的正常无提交收口：以 `RenderFrameAbortReason::ResizeRequired` 调用 lifecycle
abort/cancel、discard finalized UI frame、清除 transaction-local rollback token。cleanup 成功才映射为
`RenderFrameNotPresented(PresentationUnavailableBeforeSubmission)`；`NotReady/Timeout` 与 out-of-date 等
target-local unavailable 都不得被当成 outer Err；cleanup 任一失败才返回 Err，并把
primary target/reason 作为 context 保留。

提交后从 `SubmittedPresentationBatch::TargetOutcomes()` 精确查找 primary：

- `PresentedTarget -> RenderFramePresented`；
- `NotPresentedTarget(OutOfDate/Occluded/SurfaceLost/StillDrawing)` 映射为带阶段的
  `RenderFrameNotPresented`；
- primary target-local Failed、batch untrackable/device-lost 保持 Err；
- common progress 负责所有已提交 work 的 retirement；
- `RenderFramePresented` 只有在 primary RHI outcome、存在 lifecycle 时的
  `PresentRenderFrame()` 与 retirement 全部成功后才能返回；
- extent 只从该 primary `PresentedTarget` 读取并映射到既有 `app::FramebufferExtent`，不得事后
  查询 Window/target 或使用 render-output/layout extent 拼装；零 extent 是 invariant Err；
- 未来新增 target outcome/reason 未映射时必须编译失败，不能落入 default `Ok`；
- 全仓 call site 必须 unwrap 并 exhaustive 消费 batch/target outcome；只看 outer
  `Result::IsOk()` 不构成 primary acquired/Presented 证据。

这里的 `Presented` 精确定义为：GPU submission 可追踪，且 backend native present API 返回其规范明确的
成功/已排队 presentation status；它不声称已经测到显示器 scanout。Duct 不在没有 display-timing contract
时伪造“用户眼睛已经看到”的事实；S1-0 的逐帧视觉证据负责证明选定 reveal 机制不会在 API success 与
DWM/compositor 展示之间露出黑/白帧。

这一层不得假设现有 RHI variant 已经完全诚实。S1-C/M1-B 同时审计 backend native mapping：

- D3D12 只有 `S_OK` 进入 primary `PresentedTarget`；`DXGI_STATUS_OCCLUDED`、still-drawing 与未知
  success status 分开分类，不再用 `FAILED(result)` 的反面当“已 present”证据；classifier 同时决定该
  target 是否刷新 `GetCurrentBackBufferIndex()`；
- Vulkan acquire 的 success/suboptimal/out-of-date/surface-lost 映射到该 primary target 的
  acquired/unavailable；返回 unavailable 前必须证明没有 active batch，下一帧可重试；
- Vulkan present 的 `VK_SUCCESS`、`VK_SUBOPTIMAL_KHR`、
  `VK_ERROR_OUT_OF_DATE_KHR` 与 surface/device-lost 映射到该 primary target 的 typed outcome；
  绝不能再走当前的 `Ok -> Presented` 漏洞；
- native classifier 用纯单元测试锁定，S1-0 再用真 GPU/window 证明 deferred/cloaked handoff；
  M1-0/M1-B 另外证明多 target，不用 aux lab 替代 S1 产品 handoff。

Application 内部保存 transaction `shared_ptr` 和 one-shot
`StartupReadinessPhase::{AwaitingQualifyingPresent, AwaitingVisiblePresent, Complete}`；不使用多个 bool 拼非法状态：

1. Windows Editor 使用 `ShowAfterFirstPresentedFrame` policy，Workspace 以 user-invisible `Deferred`
   状态和最终 monitor/client geometry 创建；Linux S1
   因无 startup-presentation backend，先保持 `Immediate`，不得在未验证 Wayland/X11 hidden-present 前
   强行隐藏；
2. begin `workspace.complete_startup_handoff`；
3. 每个 pre-ready frame 执行窄 event pump：只消费 quit/OS shutdown/resize/DPI/visibility 等 lifecycle
   event；不把普通键鼠/command action 送给 Editor render path 或 global Input，也不推进 fixed simulation。
   `WindowResizeCoordinator` 增加只读 `HasPendingExtent()`/event generation，Application 不窥视其 private
   state。当前 framebuffer 与已知 RHI extent 不一致时，通过 v3 target-specific extent-change 路径请求重建，再
   执行正常 `RenderOneFrame()`；其中首个 Tick 完成 UI backend/layout；
4. 若 Err：捕获 active gate 与 root error，返回给唯一 terminalizer；外层按
   destroy Workspace/Application -> transaction `Fail()`/关闭 Splash -> 回 PM 的固定顺序收口，错误 context
   保留真正失败子系统；
5. 若 `RenderFrameNotPresented`：保持 gate Running，记录 typed reason 与 bounded
   diagnostic/detail，正常处理 resize/
   swapchain recreate 后进入下一帧；不得 complete、show 或 Ready，也不设任意 retry 次数伪造 fatal。
   `PresentationOccludedAfterSubmission` 必须走 platform event wait 或与既有 minimized path 等价的有界 CPU pacing，
   不能因 Present 立即返回而 busy-spin；这种让步不改变事实进度，也不是为了播放动画的 sleep；
6. 若 `RenderFrameNoRenderDevice` 且 policy 要求首帧：这是 invalid Application state，作为 Err 返回唯一
   terminalizer，不在 Application 内抢先 `Fail()`；
7. 若 `RenderFramePresented.presentedExtent` 与当前 `Window::GetFramebufferSize()` 不同，或
   `WindowResizeCoordinator` 仍有 initialization-time pending extent：保持 gate Running，先提交真实 resize
   并重渲染；不得 Show/Ready。Workbench persisted placement 因而不能让旧 extent 的成功帧通过；
8. Immediate policy 在步骤 7 成立后可完成；deferred policy 在 `AwaitingQualifyingPresent` 时调用 S1-0 已证明
   的 `Window::Show(NoActivate)`。Show Err 是 pre-ready failure；Show 成功只证明平台 visibility 操作成功，
   立即切换为 `AwaitingVisiblePresent` 并记录当前 event-pump generation，绝不在同一迭代 Ready；
9. deferred policy 至少再经过一次完整 event pump，吸收 show 引发的 shown/resize/DPI event；如 extent
   漂移或 coordinator pending，则走正常 resize/recreate 并继续渲染。只有 show 后新产生的 typed Presented
   与此时 framebuffer 相等、无 pending extent，且 Window 已报告 Visible，才是 visible-present confirmation；
   surface-generation stability 继续由 S1-0 backend-private probe 作为机制准入证据，不泄漏进 platform
   public API；
10. complete gate + `MarkReady()`；`OnStartupTerminal(final Ready snapshot)` 同步关闭/join startup window；
11. `Window::Activate()`；focus 失败记录明确 warning，Workspace 已可见，不把它伪装成项目加载失败；
12. Application reset transaction，重置/重新锚定 pre-ready timing/accumulator residue，后续才进入正常
    input + simulation runtime；不得在第一帧可见后补跑 startup 期间的 fixed steps。

如果 platform event 在步骤 10 前请求 Quit，Application 调用
`Abort(StartupAbortReason::UserQuit, "quit before workspace ready")`，关闭
presentation 并正常退出；不得把系统退出伪装成项目加载失败。为 stuck diagnosis，transaction 对每个 gate
记录 monotonic begin/end duration 并写结构化日志，但不把墙钟/ETA 塞进 public snapshot。

`EditorRenderPath`/Workbench 不持有 transaction 或 writer，也不在第一次 Tick 中尝试开始更早的独立 gate。UI backend
或 layout invariant 的精确原因来自既有 `Error` context；layout missing/corrupt 的恢复由既有 owner 记录
diagnostic，umbrella gate 最终仍可成功。这消除了 create-only writer 与 first-Tick 上报无法同时成立的矛盾。

### 11.2 Platform Window contract 扩展

platform 不能知道一帧是否 prepared/presented，因此只增加它能真实拥有的配置与操作：

M1-A 同时把 `WindowId`、registry、targeted event 与 multi-window capability 落入同一个
`duct_platform` contract。本节只拥有 S1 的 visibility/surface-intent 需求；两份规格中的同名类型必须
合并实现，不能各造一套 StartupWindow/MultiWindow enum。Loading 的 native HWND 不进入该 registry。

- `WindowInitialVisibility::{Visible, Deferred}`；其中 `Deferred` 是“尚未对用户可见”的语义，不泄漏
  SDL hidden 或 DWM cloak 的私有机制；
- `WindowVisibilityState::{Deferred, Visible}` 与只读 `Window::VisibilityState()`；它只报告 platform
  visibility，不宣称 compositor 已展示哪一帧；
- `WindowShowActivation::{NoActivate, Activate}`；
- `WindowSurfaceIntent::{NativeHandleOnly, VulkanSurface}`；
- `WindowDesc::initialVisibility` 与 `WindowDesc::surfaceIntent`；
- `Window::Show(WindowShowActivation) -> Result<void>`；
- `Window::Activate() -> Result<void>`；
- deferred/visible/show/activate 的状态验证与 SDL/native error 传播；重复 `Show` 返回明确 InvalidState，
  不靠幂等行为掩盖 owner bug；Show 成功表示 OS/platform 已接受并报告 Visible，不表示 Present、extent
  稳定或 event queue 已收敛。调用前后 client/drawable extent 会被记录为 diagnostic；如果发生变化，
  Application 必须在后续 event pump 重建并 post-show Present，不能在 OS 已经 show 后伪装成“没有发生
  visible transition”或尝试用一个 Err 回滚现实。

`WindowSurfaceIntent` 是 platform-owned 创建需求，不引用上层 `rhi::Backend`。Vulkan 设置 SDL Vulkan
property；D3D12 只要求 native handle，不能继续无条件声明 Vulkan。是否存在已准备帧由 Application 的
typed frame completion 决定，public platform API 不出现 `Present`/`PreparedFrame` 字样。

`duct_application` 增加
`ApplicationInitialFramePolicy::{Immediate, ShowAfterFirstPresentedFrame}`，默认 `Immediate`，因此 PM 与
runtime-app 行为不变。Windows Editor Workspace 设置 deferred policy；该 policy 在
`enableRendering == false` 时是 invalid desc，必须在创建 window 前返回 Err，不能产生永远隐藏的窗口。

生产接口实施前先完成 S1-0：Windows Vulkan + D3D12 必须证明 surface/swapchain 能在 window 未暴露
给用户时完成第一帧 present，并在 reveal 后直接显示该帧。reveal 前后 client/drawable extent 与 surface
generation 必须稳定；先创建最终 geometry，不能在 show 时临时 resize。若 SDL hidden 不能成立，允许在
probe 中验证 DWM cloak 或等价 platform-private 机制；由证据决定 `Deferred/Show` 的最终私有实现。
即使 probe 证明 reveal 稳定，产品 handoff 仍要求一次 show 后的 event-pump + visible Present；proof 是
机制准入，不代替运行期闭环。
任一 backend 都无法闭合时停止，不允许用
黑窗、强制 sleep 或先关闭 Splash 再暴露未 present 的 Workspace 顶替。

### 11.3 未来 Editor UI 重做的交接面

S1/M1 向未来 Editor UI 留五条稳定接缝：

1. 新 Editor render path 在同步创建期只接收 owner-scoped `StartupGateWriter`，报告 frozen plan 中属于它的
   真实 required gate；不取得 terminal、observer 或 transaction lifetime 权限；
2. 新 UI 的首次 backend/layout/model 工作留在第一次 `RenderOneFrame()` 内，并通过既有
   `Result<void>` 错误链向 Application 传播，不直接依赖 Splash；
3. Application 继续以 `workspace.complete_startup_handoff` 作为唯一产品 readiness gate；Immediate policy
   需要 typed Presented，deferred policy 需要 prepared Presented + Show + visible-confirmed Presented；
4. 新 UI 不需要认识 `StartupWindow`、Win32、视觉 slot、PM recovery 或 progress 线程。
5. 新 UI 若需要 detached native windows，只在 `Ready` 后显式 Required-enable M1 的
   supplemental-window/ImGui viewport contract；不修改 S1 gate plan，也不让 aux Present 推进 Ready。

反向约束：唯一允许进入当前 Workbench 的 startup 类型，是 editor-app creation context 中
create-call-only 的 owner-scoped `StartupGateWriter` 引用，用于报告其内部真实顺序；Workbench 不接触
`StartupTransaction`，writer 不得存储，也不得进入 DGUI、panel/layout/widget 或 frame API。S1 不引入任何
`StartupWindow`/视觉类型，不把当前类名写入
stable gate ID，也不为未来 UI 设计布局、toolbar、dock 或错误页面。将来 UI 推翻时，允许替换
`editor.initialize_workspace_model` 的 owner 和最终 readiness gate 内部全部 Editor 实现，但不得绕开
Application 的 typed Presented/show/visible-Present/Ready 边界。

## 12. Native startup presentation contract

### 12.1 独立 target 与 public model

新增：

- `engine/platform/startup_presentation/CMakeLists.txt`
- `engine/platform/startup_presentation/startup_window.h`
- `engine/platform/startup_presentation/startup_window.cpp`
- `engine/platform/startup_presentation/win32/startup_window_win32.cpp`
- 必要的 owner-only internal header

新增 static target `duct_startup_presentation`；`duct_editor_app` PRIVATE link，`duct_platform`、
`duct_application`、runtime-app 不反向依赖它。Project Manager 与 Workspace 目前同在
`duct_editor_app` 产品 target，因此只能承诺 PM route 不构造 presentation，不能虚假声称链接图
完全排除 PM。它是 platform-family 的窄 native presentation backend，
但与声明“零渲染逻辑”的 `duct_platform` 分开。public API 只认识一个冻结布局的 startup splash，不认识
Duct Project/Shader/Workspace，也不暴露任意 element vector 或 drawing callback：

```cpp
struct StartupImageVariant {
    std::uint16_t scalePercent; // 100, 200, 400 in S1; sorted and unique
    std::filesystem::path physicalPath;
    PixelSize expectedPixels;
};

struct StartupSplashAssets {
    std::vector<StartupImageVariant> backgrounds;
};

struct StartupSplashLayout {
    DipSize preferredClientSize; // S1 product value: 800 x 450 DIP
    DipRect brand;
    DipRect action;
    DipRect subject;
    DipRect status;
    DipRect version;
    DipRect progress;
};

struct StartupSplashStyle {
    std::filesystem::path monoFont;
    std::filesystem::path subjectFont;
    RgbaColor textPrimary;
    RgbaColor textSecondary;
    RgbaColor progressTrack;
    RgbaColor progressFill;
    DipTypography brandTypography;
    DipTypography actionTypography;
    DipTypography subjectTypography;
    DipTypography statusTypography;
    DipTypography versionTypography;
};

struct StartupSplashSpec {
    StartupSplashAssets assets;
    StartupSplashLayout layout;
    StartupSplashStyle style;
    StartupWindowPlacement placement;
    std::chrono::milliseconds revealDelay;
};

struct StartupSplashSnapshot {
    std::uint64_t sequence;
    std::string brand;
    std::string action;
    std::string subject;
    std::string status;
    std::string version;
    std::uint64_t progressNumerator;
    std::uint64_t progressDenominator;
    bool activityWithinCurrentGate;
};

struct StartupWindowAvailable {};
struct StartupWindowUnavailable { Error diagnostic; };
using StartupWindowCapability =
    std::variant<StartupWindowAvailable, StartupWindowUnavailable>;

class IStartupWindowEventSink {
  public:
    virtual ~IStartupWindowEventSink() = default;
    virtual void OnUserExitRequested() noexcept = 0;
};

class StartupWindow final {
  public:
    static auto QueryCapability() -> StartupWindowCapability;
    static auto Create(StartupSplashSpec, StartupSplashSnapshot,
                       std::shared_ptr<IStartupWindowEventSink> = nullptr)
        -> Result<StartupWindow>;
    auto Update(StartupSplashSnapshot) -> Result<void>;
    auto Close() -> Result<void>;
};
```

布局在 `Create` 前验证并冻结；运行期只能替换五个固定文字值和一个事实进度值，方向与 UE 的
pre-initialize text-slot contract 一致，但不复制 UE API。这里不是“给 stdlib/Win32 换名字”的薄
wrapper；它强制 native thread ownership、跨线程 owned snapshot、latest-wins mailbox、DPI/layout、
错误传播和 join 生命周期，同时避免把 platform 变成通用 mini UI renderer。
所有 public text 按 UTF-8 验证；Win32 backend 使用 target-private
`MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, ...)` 转换，不把普通文本伪装成 filesystem path
复用 `PathFromUtf8`。非法 UTF-8 显式 Err，截断只发生在 DirectWrite layout/ellipsis 层，不破坏
原始 owned string。

图片 density variant 是资产选择数据，不是任意 UI element。S1 catalog 必须含 100/200/400 三档；API
使用 validated owned vector 是为了将来增加 150/300 等真实密度档时不改 public struct。Create 拒绝空
catalog、重复/乱序 scale 与非法 metadata。全 catalog 的文件存在性、16:9、像素、ICC/sRGB、hash 和
license/provenance 由 repo asset checker 离线验证；runtime Create 只解码并复核当前 monitor 选中的 tier，
DPI/monitor 改变且 tier 变化时才按需解码另一档。不得为了“runtime 全校验”在 Splash 出现前读取三份
背景。

`StartupWindow` 是 move-only RAII handle，public header 只持有 opaque state；native thread/state 不可被
复制。`Create/Update/Close` 由创建它的 product/main thread 调用，native thread 只消费 mailbox；析构时
若仍 open 则执行 no-throw close/join 兜底。这样不会把现有 SDL Window 的主线程规则悄悄改成“任意
线程都能操作窗口”。

### 12.2 Windows backend

Windows v0 使用：

- `duct_editor.exe` 通过嵌入的 application manifest 在进程创建任何 HWND 前声明
  `PerMonitorV2, PerMonitor`，并保留 legacy `true/pm` declaration；
  `duct_startup_presentation` 与 SDL 不调用 `SetProcessDpiAwarenessContext()` 争抢进程全局状态，native
  thread 只验证自己的 effective window/thread awareness 与进程 contract 一致；
- 这是 `duct_startup_presentation` 的窄 native-presentation capability；它不创建 engine RHI
  device/swapchain，也不把 Direct2D 暴露到 public header；
- Win32 opaque borderless popup tool window（至少 `WS_POPUP` + `WS_EX_TOOLWINDOW`）；不出现在
  taskbar。是否组合 `WS_EX_NOACTIVATE`、owner window 或受限 topmost，必须由 S1-0 对“可移动但不抢
  Workspace 最终焦点”的实际验证决定，不在文档里凭空锁死冲突 flag；
- WIC 解码 JPEG/PNG；
- DirectWrite 绘制 Unicode 文本；
- Direct2D HWND render target 交给 DWM 合成；背景 bitmap 解码一次，重绘时只更新 dirty region；
- 不使用大尺寸 `UpdateLayeredWindow`/CPU DIB 30 Hz 全量拷贝；当前视觉是完整不透明矩形，
  layered per-pixel alpha 没有产品价值；
- 从 bundled TTF 建立 process-private DirectWrite font collection，不向系统全局注册字体；
- `d2d1`、`dwrite`、`windowscodecs` 仅作为 `duct_startup_presentation` PRIVATE Windows link；
- dedicated thread 拥有 COM apartment、HWND、WIC/DWrite/D2D 对象和 Win32 message loop；
- HWND 及所有 native drawing object 只在 dedicated thread 访问；public `Update/Close` 只发 owned
  mailbox/message，不放宽现有 SDL `Platform/Window` 主线程调用约束；
- `Create` 用一次性 handshake 等到 native resource 创建成功或返回明确 Error；
- `Update` 只复制 snapshot 到 mutex-protected latest slot，并 `PostMessage` 唤醒；不排队播放旧进度；
- `EndDraw()` 返回 `D2DERR_RECREATE_TARGET` 时在 native thread 重建 device-dependent resources；
  同一 generation 重建再次失败则关闭 presentation 并返回/记录原始 `HRESULT`，不无限重试；
- native thread 的异步 failure 是 sticky single-assignment mailbox；下一次 `Update` 必须先
  消费它，若直到 terminal 都没有新 snapshot，则 `Close` 在确保 thread/HWND 已收口后返回该原始 failure。
  成功的 `Update()` 只表示 snapshot 已成功投递，不能声称某次 `EndDraw` 已同步完成；
- native thread 只允许调用 platform-neutral、`noexcept` 的 `IStartupWindowEventSink`；产品 sink 只写
  thread-safe cancellation signal，不在 native thread 销毁窗口或操作 transaction；
- 客户区无交互控件，背景安全区按 native hit-test 提供 drag；用户主动聚焦后使用 Alt+F4/系统 Close
  表示取消整个 Editor 启动；
- `Close` 第一次发关闭消息并 join，成功后重复调用幂等返回 Ok；显式 Close 后 `Update` 返回
  InvalidState；析构只做 no-throw 安全兜底，显式 `Close` 错误仍由调用者处理；
- reveal delay 初始为 120 ms：启动更快时窗口从未 show，不人为拖慢；
- 可见时仅在 snapshot 到达或 30 Hz 动效 tick 重绘，不 busy-spin；
- Splash 用户关闭/系统关机消息先写入 first-wins `StartupAbortSignal`；writer/Ready 边界返回
  `OperationCancelled`。Application 完成 render/GPU/RHI/Window 清理后，bootstrap coordinator 才把
  transaction 终结为 `Aborted`，terminal observer 最后关闭/join presentation。

“主线程每次进度回调 pump 一下”的实现禁止进入产品，因为任一 shader/RHI 长调用都会让窗口停止
响应并被系统标成 hung。

### 12.3 Linux policy

S1 的 Linux backend 返回 typed `Unavailable` capability diagnostic。editor startup session 显式记录
一次 warning 后继续 headless；真实 progress contract、错误 gate 和 readiness boundary 仍执行。
不得注册一个随后标记 `Skipped` 的“假 splash 阶段”，因为 splash presentation 不是 engine 工作量。

## 13. 产品 presentation 与视觉规格

### 13.1 资产

已核对附件实际为 1672 × 941、24-bit JPEG，而且当前成图已经烘焙品牌文字、项目名、状态、
进度条和版本号。该尺寸只是概念图导出尺寸，不是产品规格；附件只作为视觉 oracle，不能直接
交付为 background asset。

目标 source/runtime paths（独立于即将重做的 Editor UI 目录）：

- `resources/source/design/startup/editor_startup_background_master.png`（lossless 3200 × 1800 master）
- `resources/engine/startup/editor/editor_startup_background_1x.jpg`（800 × 450）
- `resources/engine/startup/editor/editor_startup_background_2x.jpg`（1600 × 900）
- `resources/engine/startup/editor/editor_startup_background_4x.jpg`（3200 × 1800）
- `resources/engine/startup/editor/fonts/JetBrainsMono-Regular.ttf`
- `resources/engine/startup/editor/fonts/JetBrainsMono-OFL.txt`
- `resources/engine/startup/editor/fonts/Inter-Regular.ttf`
- `resources/engine/startup/editor/fonts/Inter-LICENSE.txt`
- `resources/engine/startup/editor/README.md`（来源、作者/模型、字体授权、原始尺寸、SHA256、处理记录）

背景必须是 clean plate：不含 `DUCT ENGINE`、项目名、阶段文案、进度条、版本号。若用户现有图只有
带字成图，则先生产/提供 clean plate；静态暗角/下方 vignette 可以保留，不得在代码中用黑块盖掉
烘焙文字。startup session 创建早于 Application/VFS，因此 visual spec 必须从已经由
`RunEditorBootstrap` 解析的 physical engine resource root 定位这些文件，不能假设 `/engine` 已挂载。
这组文件被定义为 **bootstrap loose bundle**：它必须在 VFS/cook 之前可直接读取，未来 pack/cook 也不得
把唯一副本藏进启动前不可用的 archive。仓库当前没有 install/package staging，因此 S1-E 必须增加
repo asset/provenance validation；在另一个正式 packaging owner 落地前，只能宣称 repo-run 完成，不能
宣称 installed distribution 完成。字体在 startup bundle 有独立 runtime copy，避免未来删除
`resources/engine/ui/**` 时把 Loading 一起删掉。

### 13.2 视觉坐标

UE 官方没有强制 Splash 像素尺寸。Duct S1 的产品决定是 **800 × 450 DIP 首选 client size**，即
16:9 小型居中 Splash；它在 100% DPI 下就是 800 × 450 物理像素，在高 DPI 下优先维持相同逻辑观感，
但 client width/height 都不得超过目标 monitor usable work area 的 70%。这条上限保证低有效分辨率/
高 DPI 组合也不会把“小窗口”变成准全屏；它是 Duct 的产品约束，不冒充 UE 标准。表中坐标为
800 × 450 design DIP：

| 元素 | Design geometry | Typography / color |
|---|---|---|
| Brand | left 18, top 20 | JetBrains Mono 9 DIP，`EditorStartupPalette::TextSecondary` |
| Info block | left 20, top 342, max width 460 | 不遮挡右侧 logo 主体 |
| Eyebrow | 20, 342 | JetBrains Mono 9 DIP，全大写，`TextSecondary` |
| Project name | 20, 358, max width 370 | Inter Regular 22 DIP，`TextPrimary` |
| Phase detail | 20, 388, max width 460 | JetBrains Mono 10 DIP，`TextSecondary` |
| Progress track | x 18, y 414, w 680, h 6 | `EditorStartupPalette::ProgressTrack/ProgressFill` |
| Version | right 22, bottom 21 | JetBrains Mono 9 DIP，右对齐，`TextSecondary` |

上述数字是第一版可验收基线，不得散落为 Win32 magic constants；由
`editor-app/app/startup/editor_startup_visual_spec.*` 单点构造。颜色由 product-owned
`EditorStartupPalette` 在同一文件定义，依据本线程 oracle 验收；不依赖当前 DGUI/Workbench theme，
避免未来 Editor UI 推翻时把 Loading 一起拖走。

缩放政策：

- editor executable manifest 在任何 HWND 前建立 Per-Monitor V2；native thread 验证 effective context，
  所有窗口几何以目标 monitor 的 physical usable work area 计算，避免 logical/physical 二次缩放；
- 令目标 DPI 比例为 `s = dpi / 96`，工作区物理尺寸为 `W × H`，安全边距
  `m = round(32 * s)`；首选 16:9 栅格 `preferredQ = round(50 * s)`，可容纳栅格
  `fitQ = floor(min((W - 2m) / 16, (H - 2m) / 9))`，小窗口上限
  `smallQ = min(floor(7W / 160), floor(7H / 90))`（用 64-bit 整数运算表达 70%，不使用浮点），最终
  `q = min(preferredQ, fitQ, smallQ, 200)`；窗口为 `16q × 9q`，design scale 为 `q / 50`，并居中；
- `16 × 9` 栅格保证整数物理尺寸仍严格为 16:9，不会因分别 round width/height 产生 aspect drift；
  完整显示、不 crop、不拉伸；`q <= 200` 保证不超过 3200 × 1800 master；
- `fitQ <= 0` 时返回 capability diagnostic 并继续 headless；不得创建零/负尺寸窗口；
- `q <= 50` 选 1x，`50 < q <= 100` 选 2x，`100 < q <= 200` 选 4x；只从不低于目标
  physical client size 的最近档向下采样，不把低密度图放大；
- 三档 runtime asset 都是产品完成 gate。尺寸、色彩空间或 aspect 不符时 presentation 明确失败并
  记录 diagnostic，然后继续 headless；不得临时改选附件原图；
- runtime asset 使用 sRGB；README 固定可复现生成工具/参数和 source/runtime SHA256。规格不在没有
  真实资产工具链证据时拍脑袋锁死 JPEG quality/chroma 参数；
- PM 与 CLI 首版统一使用 cursor 所在 monitor，无法解析时显式回退 primary monitor 并记录 diagnostic；
- DPI/monitor 改变时在 native thread 重建 render target、重新选择 asset tier 并布局；旧 bitmap 只在
  新 target 成功后释放，失败则关闭 presentation、记录 diagnostic 并继续 headless startup。

纯 sizing fixtures 固定为：

| Physical work area | DPI | `q` | Startup client size | Asset tier |
|---:|---:|---:|---:|---:|
| 1366 × 768 | 100% | 50 | 800 × 450 | 1x |
| 1920 × 1080 | 100% | 50 | 800 × 450 | 1x |
| 3840 × 2160 | 100% | 50 | 800 × 450 | 1x |
| 1920 × 1080 | 150% | 75 | 1200 × 675 | 2x |
| 1920 × 1080 | 200% | 84 | 1344 × 756 | 2x |
| 3840 × 2160 | 300% | 150 | 2400 × 1350 | 4x |
| 1280 × 720 | 200% | 56 | 896 × 504 | 2x |

### 13.3 动态内容

- eyebrow：PM 打开为 `OPENING PROJECT`，CLI 为 `STARTING EDITOR`；
- project name：启动 session 初始显示通用 `Resolving project`，不用 path stem 伪装真实项目名；
  handoff manifest 验证成功后立即替换成 `Project.name`。显示名永不参与身份判断；
- status：`EditorStartupTextCatalog` 用 gate ID 解析产品 label；unknown ID 在 session Create 就是
  contract error，不在绘制时临时回退成 ID。detail 只显示可证明且不含绝对路径的当前对象名；完整路径
  只进日志。只有 owner 以后提供真实总量时才
  显示例如 `Loaded 12 / 32`；
- version：`DUCT EDITOR {core::VersionString()}`；
- 项目名先压缩到最小 14 DIP，再使用 DirectWrite cluster-aware character trimming + ellipsis；禁止按
  UTF-8 byte 截断，也不为 middle-ellipsis 引入当前仓库不存在的 Unicode 分段依赖；
- DirectWrite 字体顺序为 bundled JetBrains Mono/Inter，再由 DirectWrite 做缺字 glyph fallback；
  resolved fallback family 只在 debug diagnostic 记录，不修改原始 Unicode 文本。

### 13.4 动效

- 省略号由 presentation thread 以 400 ms 节奏循环 0..3 个点，不要求启动线程发事件；
- progress fill 在 120 ms 内向事实值插值，绝不超前或回退；
- 当前 gate 无局部进度时，在尚未获得的一个 gate 区间内显示低亮活动光；它不能改变 fill 终点；
- 完整 readiness chain 成功后的 Ready snapshot 到达时 fill 到 100%，立即完成关闭/焦点交接；没有
  强制停留；
- reduced-motion 后续可加 policy；S1 不为此创建全局 accessibility system。

## 14. 未来预加载与校验兼容矩阵

| 未来能力 | 进入启动链路的前提 | 正确阶段/政策 | S1 预留 |
|---|---|---|---|
| 项目 Asset DB open/migration | editor-owned DB、schema/version、锁与恢复政策已实现 | required index open 可 pre-ready；全量 source discovery post-ready | stable ID 命名规则，不写实现 |
| Asset manifest/bundle validation | 项目配置明确声明 required bundles | required mount/manifest pre-ready fatal；optional content post-ready | 新版本预先增加 always-present resource-policy umbrella gate；运行中解析到的 bundle 只成为其 detail/local progress，transaction 不执行 loader callback |
| Driver pipeline cache | backend 有 device/driver/schema compatibility + disk payload | load before pipeline create；miss/incompatible diagnostic + rebuild，不 fatal | `render.*` 命名域保留 |
| Required pipeline prewarm | render pipeline owner 能给出确定 required set 和中性 progress contract | first-frame required pre-ready；其余 background | owner contract 落地后才可报 local count |
| Runtime shader compile | compiler service、cache key、diagnostics、cancel contract 完整 | required compile fatal；cache hit 可 recovered/detail | 不显示不存在的 compile 文案 |
| Plugins | manifest/version/dependency/lifecycle/extension registry 完整 | 支持该能力的产品版本在 Create 前固定放入一个 owner umbrella gate；运行中发现的插件只作为该 gate 的 detail/local progress | 不做 callback-list registry，不承诺 S1 plugin ABI |
| Import/cook/thumbnails | Editor Task Center 与真实 producer 已实现 | 默认 post-ready；未来若允许 manifest 声明 required，必须先有 always-present policy gate，不能解析后插 gate | 不进入 S1 gate plan |
| VCS/source-control | provider contract 与 credential/error UI 存在 | post-ready degraded service | 不进 Loading |
| Audio/physics/scripting | 对应 runtime subsystem 已真实落地 | 由 subsystem owner 声明 required/optional | 当前无阶段 |

新增能力的准入问题固定为六项：contract 是否存在、真实入口是否调用、谁拥有 lifetime、invalid state
是否可表达、failure 是否可观察、哪条测试/场景证明。六项未闭合不得把文案加进 Loading。

扩展规则补充：

- 新 gate 只能引用 owner-defined `StartupGateId` constant；不得复制 raw string；
- gate order 由真实 dependency order 决定，不按文案或预计耗时排序；
- product/platform/build capability 在 transaction Create 前已知且不适用时不进入 plan；S1 不提供
  `Skipped`。项目 manifest/config/运行时发现结果不能改变 plan shape；支持这类能力的新产品版本必须先
  预置一个始终执行 policy resolution 的 owner umbrella gate，具体对象再用 detail/local progress 表达；
- optional cache miss/incompatible 通常是 `Recovered` 后走真实 rebuild，不是 fatal，也不能冒充 cache hit；
- 新 provider 的局部进度必须是 immutable total 或 owner 能解释 total 变化的版本化 contract；扫描式未知
  total 只报 detail；
- 任何跨进程、持久 telemetry、remote launcher 消费都走新 versioned adapter，不直接依赖 C++ snapshot。

## 15. 分段执行计划

### S1-0 — 先证明窗口/首帧交接，不铺生产 API

目标：在任何 production contract 落地前，用 Windows-only 隔离 probe 证明“小型 Splash 持续可见、
Workspace 对用户不可见、后台完成真实 first present、surface-stable reveal 后直接显示已准备帧、随后
可再完成一帧 visible Present”在 Vulkan 与 D3D12 都成立。

允许改动仅限可删除的 `labs/startup_handoff_probe/`、对应 lab CMake 登记、lab README 和
`docs/reference/startup-handoff-probe-baseline.md`；lab 只向下依赖 `engine/`，production 不得依赖 lab。
probe 不创建最终 public API，不修改受保护 Editor UI。

按顺序执行：

1. 给 probe executable 嵌入 Per-Monitor V2 manifest；在任何 HWND 前验证 process awareness，禁止靠
   late process-DPI API 修补；
2. 用固定 800 × 450 DIP native prototype Splash 和明显非黑色的 Workspace clear color 建立视觉基线；
3. 在最终 monitor、DPI、client geometry 确定后，先验证 SDL hidden window 路径：create surface/
   swapchain、render/present、再 show；
4. 若 backend 明确不支持 hidden present，只在 probe 中验证 DWM cloak/等价 platform-private 机制，
   不静默换方案；
5. 分别记录 Vulkan、D3D12 的 create/native-present-result/RHI-outcome/show/post-show-present 结果、错误和屏幕录制/
   逐帧截图；Vulkan 区分 success/suboptimal/out-of-date，D3D12 记录原始 HRESULT 而不只记
   `SUCCEEDED`；
6. reveal 前后记录 client size、drawable extent 与 swapchain/surface generation；发生变化的机制判失败，
   不得用 pre-reveal 旧帧通过验收；
7. probe 内验证 native Splash 与 visible/deferred SDL Workspace 的 effective DPI awareness 都等于
   manifest contract；验证 Splash 可移动、不让 Workspace 最终焦点丢失，据此固定 Win32
   style/activation 策略。真实 Project Manager/CLI 产品路径留到 S1-D 的 executable integration gate，
   不用 lab 窗口冒充产品证据；
8. 把胜出机制、失败机制、原始 native status 和状态顺序回写本规格，再进入 S1-P。

每条 S1-0 证据必须记录 stable run ID/UTC time、repo commit + dirty status、完整 configure/build/run 命令、
compiler/toolset 与 Windows/Vulkan SDK/runtime 版本、Windows build、GPU vendor/device/driver、Vulkan
loader/API/extension/feature 或 D3D12 feature level/DXGI swap effect+flags、显示器拓扑/refresh/DPI、实际
present mode、原始 validation/debug-layer 输出，以及录屏/逐帧截图 artifact。每个 artifact 必须有可移交的
repo-relative locator 或 durable URI、capture tool/version 和 SHA-256；本机临时绝对路径不能作为唯一证据。
证据只认证该环境与明确 capability 组合；OS、driver、SDK/runtime 或 presentation policy 变化后必须重跑，
不能把单机绿色结果写成所有 Windows 设备的普遍事实。dirty-tree run 只能用于诊断；满足 S1-0 完成门的
准入 run 必须在可检出的 clean commit 上重跑。

完成门：两个 backend 都无黑/白 Workspace 帧、无先 show 后 prepared present，reveal 前后
surface-stable、post-show Present 成功，probe 进程内 native/SDL 窗口 DPI awareness 一致，且小型 Splash
可移动；evidence ledger 的环境 fingerprint、命令和原始 artifacts 完整可复核。任一 backend 不成立，停止
Track S 并报告证据；不得先实现后赌。

#### S1-0 执行记录（2026-07-20）

S1-0 已在 clean commit `9a2e3216d8201ad7b0af660b5276d44d03bae9d4` 通过。详细环境、命令、
raw artifacts、逐文件 SHA-256 与适用边界以
[`docs/reference/startup-handoff-probe-baseline.md`](../reference/startup-handoff-probe-baseline.md)
为准。

- 胜出机制固定为双 backend 共用 `sdl-hidden`：final geometry hidden create -> backend create ->
  prepared Present -> `SDL_ShowWindow` + no-activate Z-order -> event pump/settle -> post-show Present ->
  close Splash -> activate。production 不得静默替换为另一套顺序；
- D3D12 hidden/post-show `Present` 都返回精确 `S_OK`（raw HRESULT `0x0`），flip-discard back-buffer
  index 分别 `0 -> 1`、`1 -> 2`；只有精确 `S_OK` 被分类为 Presented；
- Vulkan hidden/post-show 的 acquire、queue Present、per-swapchain result 与 queue idle 都是
  `VK_SUCCESS`；实际启用 instance extensions 为 `VK_KHR_surface`、`VK_KHR_win32_surface`、
  `VK_EXT_debug_utils`，device extension 为 `VK_KHR_swapchain`，optional core feature count 为 0；
- 两条路径 reveal 前后 client/drawable/swapchain extent 都保持 `1280 x 720`，window/surface、
  swapchain 与 generation identity 稳定；clean run 均保持 foreground owner 不变，后续 focus handoff 成功；
- D3D12/DXGI debug 为 0 warning/0 error；Vulkan validation 为 0 warning/0 error；prepared、post-show、
  activated 三帧截图均通过 HWND ownership 与预期 clear-color 检查，并经人工复核无黑/白 Workspace 帧；
- `dwm-cloak`、`offscreen-visible`、`layered-alpha` 只保留为 Vulkan dirty diagnostic，不准入、不进入
  production。未带 HWND ownership sampling 的 Desktop BitBlt 证据方式已被拒绝；capture-only Z-order
  override 不是 reveal 机制；
- 该结论只覆盖基线账本记录的单一 OS/driver/SDK/runtime/GPU/display/presentation-policy 组合。环境变化
  必须重跑；direct-RHI lab 通过不代表正式 Editor 已有 D3D12 backend selection 或正确 surface intent。

### S1-P — 产品 backend selection 与 Window surface intent 前置闭环

启动时基线原因（现已由本节闭合）：S1-P 前 `Application::Create()` 构造 `RHIConfig` 时没有设置
`preferredBackend`，默认只走 Vulkan；`Platform::CreateWindow()` 又无条件设置 SDL Vulkan property。
S1-0 的 direct-RHI lab 证据不能冒充 Editor 产品入口。

改动：

- `engine/core/config/engine_config.h/.cpp` 与 config tests；
- `engine/platform/platform.h`、`sdl3/platform_sdl3.cpp` 与 platform policy tests；
- `engine/application/application.cpp` 与 application tests；
- `config/engine.toml` / `config/project_manager.toml` 仅在需要显式值时更新，默认继续 Vulkan。

按顺序执行：

1. 给 `[rendering]` 增加 `backend = "vulkan" | "d3d12"`，解析为 core-config-owned
   `RenderingBackend::{Vulkan, D3D12}`，不让 config 反向引用 RHI 类型；默认 Vulkan，未知值显式
   Err，不 fallback；
2. 增加 backend-neutral `WindowSurfaceIntent::{NativeHandleOnly, VulkanSurface}`，验证 Vulkan 才设置 SDL
   Vulkan property，D3D12 使用 native-handle-only；lower platform 不引用 `rhi::Backend`；
3. Application 单点把 config backend 映射到 Window surface intent 与 `RHIConfig::preferredBackend`；
4. `DUCT_RHI_ENABLE_D3D12=OFF` 或非 Windows 请求 D3D12 时保留 dispatch 的显式 unsupported/disabled
   Error，不回退 Vulkan；
5. 纯单元测试固定 config -> surface intent/RHI config 映射；opt-in GPU integration 再用临时
   config 分别创建 Vulkan/D3D12 Application，断言实际 `RHIDevice::GetBackend()` 与窗口
   surface intent 一致，不把需要 GPU/window 的用例塞入默认 unit CTest；
6. 文档声明这是 additive config：旧文件缺字段继续 Vulkan，无迁移；未知未来值 fail-closed。

完成门：同一正式 Application 创建链能由 config 确定地进入 Vulkan 或 D3D12，且不存在
“配置 D3D12、实际 Vulkan”或 D3D12 window 仍被强制声明 Vulkan 的状态。未闭合不得进入 S1-A。

#### S1-P 执行记录（2026-07-20）

S1-P 已通过，后续阶段必须复用这里落地的单一选择链，禁止在 Editor/bootstrap/local lab 再做第二套
backend 映射：

- Core config 在 `1492ccd9` 增加 additive `rendering.backend`；缺字段保持 Vulkan，未知/未加引号值
  fail-closed；
- Platform 在 `ff318a27` 增加 `WindowSurfaceIntent` 与唯一 SDL property policy；纯属性测试证明
  `NativeHandleOnly` 不产生 Vulkan property、`VulkanSurface` 才产生，未知 intent 返回 `InvalidData`；
- Application 通过 `RenderingBackendSelection` 一次性生成 Window surface intent 和
  `RHIConfig::preferredBackend`，并在 device 创建后核验 `RHIDevice::GetBackend()`；D3D12
  disabled/unsupported 仍由 dispatch 返回显式 `BackendFailure`，Application 没有 Vulkan retry；
- `duct_test_application_backend_selection` 3/3、Application unit label 74/74、相关 Platform tests
  54/54、D3D12-enabled dispatch 4/4 通过；`duct_runtime`、`duct_editor` 与双后端 integration target
  在 MSVC+Ninja `/W4 /WX` 下编译通过；
- 同一 Ninja tree 临时以 `DUCT_RHI_ENABLE_D3D12=OFF` 重配置后，dispatch 4/4 通过，正式
  Application D3D12 负向用例收到 `BackendFailure: D3D12 backend is disabled in this build`，factory
  未被调用且没有 Vulkan fallback；随后已显式恢复 `DUCT_RHI_ENABLE_D3D12=ON` 并重建最终目标；
- opt-in `duct_test_application_backend_selection_gpu` 2/2 通过：临时 Vulkan TOML 得到实际 Vulkan
  device 且 SDL window 含 Vulkan flag；临时 D3D12 TOML 得到实际 D3D12 device 且 SDL window 不含
  Vulkan flag。两条都从正式 `Application::Create()` 入口执行，不使用 direct-RHI lab 代替。

### S1-A — Startup contract

改动：

- 新增 `engine/application/startup_transaction.h/.cpp`；
- 更新 `engine/application/CMakeLists.txt`；
- 若新增测试子目录，同步更新 `tests/unit/CMakeLists.txt`；
- 新增 `tests/unit/application/test_startup_transaction.cpp` 并登记 target
  `duct_test_startup_transaction`。

按顺序执行：

1. 先写 invalid plan、duplicate ID、out-of-order gate、local fraction、terminal state，以及 writer
   empty/unknown/non-contiguous/overlapping/duplicate segment 签发、cross-segment mutation、foreign active gate
   mutation 与 exhausted writer reuse 的失败测试；
2. 实现 `StartupGateId` validation、plan validation、transaction state machine 与 move-only
   `StartupGateWriter`；writer 使用 weak control + segment token，gate mutation 只存在于 writer，terminal
   mutation 只存在于 transaction；
3. 实现普通 snapshot/terminal callback 分离、observer error detach；
4. 实现有界有理数 progress snapshot；
5. 补 ready/fail/abort one-shot、shared lifetime、terminal close/detach、writer terminal/expired fail-closed、
   writer 不保活 observer/native resource 和 compile-time 无 terminal surface 测试；
6. 补 module-owned gate constant 与 product text-catalog completeness test。

完成门：不接任何真实启动代码时，纯 contract 已能证明全部状态不变量、segment authority 与 terminal
authority 不可由同一个下层 capability 获得。

#### S1-A 执行记录（2026-07-20）

S1-A 的纯 contract 已通过；本阶段没有把 transaction 接入任何真实启动路径，也没有创建假 gate：

- 新增 `StartupGateId`、冻结 `StartupGateSpec` plan、`StartupTransaction`、owned snapshot、普通/terminal
  observer callback，以及 move-only `StartupGateWriter`；
- ID 统一校验 ASCII lower-snake dotted namespace、至少两段与 96-byte 上限；空 plan、重复 ID 和非法 ID
  fail-closed；
- writer 只持 weak control + transaction-local segment token，空/unknown/non-contiguous/overlap/duplicate
  签发、越序、跨 segment、foreign active gate、exhausted、moved-from、terminal、expired、foreign-thread 与
  observer-reentrant mutation 全部返回显式错误；编译期断言证明 writer 没有 Fail/Abort/MarkReady surface；
- local progress 使用 `uint64_t` 有理数和无乘法溢出的精确比较，拒绝 zero-total/over-total，并对 owner
  回退样本保持 monotonic visible fraction；snapshot 的 ID/detail 都是 owned copy，sequence 从 1 严格递增；
- Ready/Failed/Aborted 互斥且 one-shot；Fail 必须绑定 active gate 且不增加 completed count；null observer
  保持完整 headless state machine；observer 首错被保存并立即 detach，terminal callback 最多一次且结束后
  不再保活 observer/native resource；writer 本身不延长 transaction/observer lifetime；
- `duct_test_startup_transaction` 在 MSVC+Ninja `/W4 /WX` 下 18/18 通过，Application unit label
  92/92 通过，`duct_runtime` / `duct_editor` 完成链接。产品 module-owned gate
  constants、text catalog 与真实执行点仍按 7.3 的同 patch 规则在 S1-C 接线时一起落地，禁止提前制造只在
  plan 中存在的假事实。

### S1-B — Bootstrap outcome 与项目身份

改动：

- `editor-app/app/bootstrap/editor_app.h/.cpp`
- `editor-app/app/bootstrap/editor_bootstrap.h/.cpp`
- `engine/application/application.h/.cpp`
- `engine/application/render_path.h` 与全仓 render-path shutdown signature migration
- `tests/unit/editor_app/test_editor_bootstrap.cpp`
- `tests/unit/application/test_application_resource_root.cpp` 或新增聚焦测试

按顺序执行：

1. 给 `EditorLaunchDesc`/`ApplicationDesc` 增加 expected ProjectId；
2. 把 `EditorBootstrapPlan` 的预加载 `config::Project` 改成 internal launch candidate，确保项目 IO
   发生在 startup session/validation phase 内；
3. 在 handoff load 后得到 expected ID，并在 Application-owned `LoadProject` 后再次比较；
4. 先把 `RunEditor`/test seam 改为 typed `EditorWorkspaceRunOutcome`；
5. 增加 neutral `RenderPathShutdownDisposition`，固定 pre-ready failure teardown：capture gate/error ->
   `StartupFailed` shutdown/destroy partial/full Application/Workspace -> transaction Fail/close presentation ->
   typed outcome；用 fake persist/destruct/terminal trace 锁定“不 commit、先 destroy、后 terminal”的顺序；
6. coordinator 对所有 transaction-scoped pre-ready failure 回 PM；只有真实 PM request 才携 workspace
   recovery；process-bootstrap prerequisite 不伪造为 workspace outcome；
7. 测 startup failure recovery 一次、已 Show 后失败仍先销毁 Workspace 再关闭 Splash、重复失败无 stale
   recovery、CLI startup error、post-ready fatal。

#### S1-B1 Project identity 执行记录（2026-07-20）

S1-B 的 ProjectId 时间窗已作为独立可验收子任务通过；typed outcome 与 shutdown disposition 仍按本节
步骤 4—7 继续执行：

- `ResolveEditorBootstrap()` 不再提前 `LoadProject()`，只把 CLI path 或 PM typed request 归一化为 owned
  `EditorWorkspaceLaunchCandidate`；coordinator 进入 Workspace 状态后才执行 manifest IO；
- PM candidate 保留 expected ProjectId 与 recent/create origin，CLI candidate 初始不伪造二者；validation
  失败统一回 Project Manager，且只有真实 PM origin 才附带 recovery；
- validation 得到的 canonical path 与 ProjectId 经 `EditorLaunchDesc.expectedProjectId` 传入
  `ApplicationDesc.expectedProjectId`；Application 在自己的 `LoadProject()` 结果上再次比较，identity
  mismatch 在 Platform startup 前以 `InvalidData` 显式失败并同时报告 expected/loaded ID；
- MSVC+Ninja 聚焦编译完成，ProjectId/bootstrap 聚焦 CTest 21/21 通过，`duct_runtime` / `duct_editor`
  完成链接。完整 Application/editor-app label、architecture/tooling gates 作为本子任务提交前证据执行。

#### S1-B2 Shutdown disposition 执行记录（2026-07-20）

S1-B 的 cleanup/commit 分离已作为第二个独立子任务通过；typed pre-ready outcome 仍按步骤 4、6、7
继续执行：

- `IRenderPath::Shutdown` 全仓一次性迁移到 `RenderPathShutdownContext`，由 Application 持有并传递
  `RenderPathShutdownDisposition::{NormalExit, StartupFailed, RuntimeFailure}`；无双签名 compatibility shim；
- 当前 Application 对成功 `Run()` 记录 `NormalExit`，对失败记录 `RuntimeFailure`；`StartupFailed` 已是
  closed contract，但只有下一子任务的 startup-aware owner 才能选择，Editor 不猜 transaction state；
- `EditorRenderPath` 把 Normal/Runtime 映射为 `EditorWorkbenchShutdownPolicy::PersistUserState`，把
  StartupFailed 映射为 `DiscardTransientState`，未知 enum 返回 `InvalidData`；Workbench 不依赖
  `StartupTransaction`；
- `editor_settings.toml` 写入从 frame 内滚轮调速路径收敛到唯一 shutdown commit point，因此 discard
  路径没有更早的 settings write 可穿透；当前没有产品 layout shutdown writer；
- MSVC+Ninja 聚焦 policy/contract CTest 5/5 通过，runtime/editor、两项 labs、Application GPU test target
  和受影响单测 target 均完成编译链接；默认 MSVC+Ninja 全量 build 344/344 完成；Application/editor-app
  标签 297/297 通过，另 2 项 configured GPU test 保持显式 disabled；include/UI/error policy、build graph、
  ArchMap source/generated/tests 与 `git diff --check` 全部通过。

#### S1-B3 Typed workspace outcome consumer 执行记录（2026-07-21）

S1-B 的 typed downstream route 已作为第三个独立子任务通过；startup transaction producer、有序 teardown
与真实 `StartupFailed` disposition 选择仍按步骤 5、7 继续执行：

- `RunEditor()` 与 `EditorBootstrapOperations::runEditor` 一次迁移为 closed
  `Result<EditorWorkspaceRunOutcome>`；成功 application run 映射为 `EditorWorkspaceUserExit`，当前没有
  readiness 证据的 Application create/run error 继续作为外层 `Err`，不猜测 pre-ready；
- coordinator 消费 `EditorWorkspaceStartupFailed{gateId, failure}` 后构造新的 PM plan；startup error detail
  保留稳定 gate ID 与完整 `FormatError(failure)`，PM-origin 保留原 ProjectId/origin/error recovery，direct
  CLI 不伪造 recovery；
- user exit 终止 coordinator，outer `Err` 直接向上传播；连续 typed startup failure 每次替换 plan，第二轮
  Manager 不得看到第一轮 gate/recovery；
- `duct_test_editor_bootstrap` 聚焦 build 与 `duct_editor` 链接完成，bootstrap CTest 21/21 通过；默认
  MSVC+Ninja 全量增量 build 29/29 完成，editor-app label 203/203 通过；include/UI/error policy、build graph、
  ArchMap source/generated/tests 与 `git diff --check` 全部通过。

完成门：不需要 splash，也能证明启动失败路径已经产品闭合。

### S1-C — 真实 gate 与 typed frame-completion/readiness 基础

本阶段与 M1-B 是同一个 RHI v3 原子 migration gate；不得先实现一个仍隐含单 swapchain 的 S1 v3。

改动：

- `engine/application/application.h/.cpp`
- `engine/application/internal/application_internal.h`
- `engine/application/internal/render_frame_transaction.h`、`engine/application/render_frame_transaction.cpp`
- `engine/application/game_loop.cpp`
- `engine/application/window_resize_coordinator.h/.cpp`
- `engine/application/create_render_path.h`
- `engine/application/app_scene_render_path_adapter.*`
- `engine/rendering/rhi/rhi_handles.h`
- 新增 `engine/rendering/rhi/rhi_presentation.h`
- `engine/rendering/rhi/rhi_device.h`
- `engine/rendering/rhi/rhi_rendering.h`
- `engine/rendering/vulkan/vk_swapchain_status.h`、`vk_swapchain.*`、`vk_frame_executor.*`
- `engine/rendering/d3d12/d3d12_device.cpp` 与新增 backend-private present-status classifier
- `editor-app/app/render/editor_render_path.*`
- `editor-app/app/workbench/editor_workbench.*`
- startup scene/layout 相关窄调用点
- `tests/unit/rendering/test_rhi_frame_resource.cpp`
- `tests/unit/rendering/test_rhi_bind_groups.cpp`（`kRhiApiVersion == 3`）
- `tests/unit/rendering_vulkan/test_vulkan_swapchain_status.cpp`
- 新增 `tests/unit/rendering/test_d3d12_present_status.cpp` / `duct_test_d3d12_present_status`
- 全仓 `RHIDevice` implementations、FrameGraph attachments 与 test mock 的 presentation-batch migration
- application/editor-app 相关 tests

M1-B 列出的 per-target registry、backend/factory、retirement 与 integration files 同属本 gate；这里不复制
第二份不一致文件清单。

按顺序执行：

1. 增加 application/editor module-owned gate constants、ordered spans 与 plan-order/text-catalog test；按真实
   Workbench 顺序固定 document services -> startup scene -> workspace model；
2. 把 factory 改为 move-only `RenderPathCreateContext`，只携 editor owner segment 的
   `StartupGateWriter`，全仓一次性迁移；不保留双签名 shim，也不把完整 transaction 传给 RenderPath/Workbench；
3. 真实 owner 通过对应 writer 在每个真实创建调用周围 begin/complete/recover，Err 原样上传给唯一
   terminal owner；factory 成功返回前验证 editor segment 已耗尽；shader/pipeline 不下传 writer 或
   application transaction；
4. 给 startup scene 实现精确 Recovered/Fatal 分类；
5. 把 `StartupFailed` shutdown 映射为 Workbench `DiscardTransientState`；验证 first-Tick/present/show 失败
   不写 editor settings/layout，正常退出保持既有 persist；
6. 与 M1-B 一次落 `PresentationTargetHandle`、explicit presentation attachment、
    `BeginPresentationBatch`、common progress 与 per-target submit outcomes；primary factory 显式返回
    primary target，target info 记录创建时的 typed WindowId，Application 验证 primary Window/target
    identity 绑定；所有旧 implicit swapchain API/attachment 一次删除，`kRhiApiVersion` 2 -> 3；
7. 审计 backend native result -> primary target outcome：Vulkan acquire-time out-of-date 是
   unavailable/continue，不是 fatal Err；D3D12 只把 `S_OK` 视为 Presented，occluded/still-drawing/
   unknown status 分开并保留 native code；Vulkan 把 success/suboptimal/out-of-date/surface-lost 按官方
   语义映射，尤其消除当前 present-time out-of-date 的 `Ok -> Presented` 漏洞；Presented target 原子携带
   提交时捕获的非零 extent；D3D12 status 同时驱动对应 target 的 back-buffer-index bookkeeping；
8. 把 frame transaction/product driver 返回值升级为 `RenderFrameCompletion`，exhaustive 映射 primary
   target outcome；batch Inactive 使用 `ResizeRequired` lifecycle/UI 正常无提交收口，不调用
   `AbortPresentationBatch`；Active recording failure 才 exactly-once Abort；
   保持普通 game loop 对 out-of-date/deferred 的 continue 语义，并对持续 occluded 使用 event wait/有界
   CPU pacing，禁止 hot loop；
9. Application 在首次 frame 前开始 umbrella gate，UI backend/layout 不另建不可达 gate；
10. startup pending 时让 game loop 只处理 quit/resize/DPI/visibility，屏蔽普通 input/action 和 fixed
   simulation；Ready 时重新锚定 timing/accumulator，不补跑等待期间的 simulation；
11. `RenderFrameNotPresented` 保持 gate Running；S1-C 仅在现有 visible/immediate policy 下
   以 typed `RenderFramePresented` 完成 gate；但先要求 presented extent 等于当前 framebuffer、且没有
   pending initialization resize，再 one-shot Ready；pre-ready frame 在 render 前主动用既有 resize path
   reconcile Workbench placement 后的 framebuffer/primary-target extent，不前向依赖 S1-D 的 Show API；
12. 处理 pre-ready quit -> Aborted，不回 PM；
13. 分别测 acquire-time out-of-date（无提交 rollback）、present-time out-of-date（有提交 retirement）与
     occluded 都不 ready，下一帧 Presented 才 ready；first-Tick/UI/layout/真正 present failure 不 ready，
     多次 retry 期间 simulation/action count 保持 0，成功只 ready 一次，首个 post-ready frame 不补跑 fixed
     steps，terminal 后 Application 已释放 transaction；静态审计全仓无
     `BeginPresentationBatch().IsOk()`/仅检查 outer Result 就继续 frame 的旧模式；
14. 跑 M1-B 的 one-target/four-target contract，证明 S1 primary-only 使用同一 API，不存在 v3 后立即
    二次迁移。

完成门：不依赖 startup window 或 deferred Show，headless observer 日志能按真实顺序完整覆盖 request 到
typed primary `RenderFramePresented`；native->target outcome->frame 三层映射各有失败测试；M1-B 的
multi-target public/backend migration 同时 build/test 闭合。

### S1-D — Startup presentation target 与 Workspace visibility

改动：

- `engine/platform/startup_presentation/**`
- `engine/platform/window.h`
- `engine/platform/sdl3/window_sdl3.*`
- `engine/platform/CMakeLists.txt`（只登记独立 subtarget，不把 2D source/link 塞入 `duct_platform`）
- `resources/windows/editor.manifest`、`resources/windows/editor.rc`、`editor-app/CMakeLists.txt`
- `tests/unit/CMakeLists.txt`、`tools/check_include_boundaries.py` 与对应 checker tests
- `tests/unit/startup_presentation/test_startup_window_model.cpp`
- `tests/unit/platform_sdl3/` 的 visibility policy tests
- Windows-only startup window integration seam/test

按顺序执行：

1. 先嵌入 editor Per-Monitor V2 manifest，并用 Windows integration seam 证明进程首个 HWND 前已生效；
   记录正式产品的当前视觉与交互证据，不依赖历史 Project Manager preview baseline；
2. 落纯 visual validation/latest-wins mailbox tests；
3. 按 S1-0 结论增加 `Deferred`/`Show`/visibility-query/activate contract 和 SDL/platform policy tests；
   platform API 不出现 Prepared/Present 语义，Show 后 extent drift 作为 fact 交给 Application 重渲染，
   不伪造可回滚的 visibility Err；
4. 实现 Win32 thread create handshake/message loop/sticky async failure/close join；
5. 接 WIC background decode、DirectWrite fonts/text、Direct2D HWND/DWM composition；
6. 实现 fixed-slot layout、drag、user-close-headless、reveal delay、DPI/multi-monitor、30 Hz 动效；
7. 实现 Linux unavailable capability diagnostic；
8. 机器化 include/link 边界：production 只允许 `duct_editor_app -> duct_startup_presentation`（unit
   tests 可直接链接），禁止 presentation 引用 application/editor UI/RHI/SDL internals，且
   `duct_platform` 不链接 d2d1/dwrite/windowscodecs；
9. 跑正式 Project Manager 的 DPI/interaction contract 与人工视觉 gate；任何交互或 DPI 漂移都是 stop
   gate，不用历史截图掩盖 manifest 回归，也不让截图反向定义主题。

步骤 1 已于 2026-07-21 通过：`duct_test_editor_process_dpi_awareness` 启动真实
`duct_editor.exe --diagnose-process-dpi-awareness`，该入口在 `wmain` 的 bootstrap/SDL/HWND 之前早退，
同时验证嵌入 manifest 的两代 DPI declaration 与 Windows 建立的 effective Per-Monitor V2 context；测试
标记为 `no_window`，不会触发产品窗口。

步骤 2 已于 2026-07-21 通过：独立 `duct_startup_presentation` target 已建立纯数据 visual contract、
完整 spec/snapshot validation 与跨线程 owned latest-wins mailbox；`duct_test_startup_window_model` 覆盖
100/200/400 density metadata、固定 slot、颜色/字体/typography/placement/reveal delay、单行 UTF-8、
bootstrap sequence 0、stale/duplicate/invalid/regressing update、跨线程 ownership 与无溢出有理数比较。
此切片尚无 public native window/Win32 compositor，也未链接产品路径。步骤 3 的
`Deferred` / `Show(NoActivate|Activate)` / `Hide` / visibility/focus query / `Activate` contract 与 SDL policy
tests 已由 M1 平台地基先行落地，不重复造第二套 visibility API。

步骤 4 已于 2026-07-21 通过：public `StartupWindow` 已是 move-only opaque RAII handle；Windows backend
在 creator-thread contract 下，用 dedicated STA thread 独占隐藏 `WS_POPUP + WS_EX_TOOLWINDOW` HWND 与
message loop，Create handshake 在 COM/Per-Monitor V2/HWND/initial owned snapshot 成功后才返回。Update 只向
latest-wins mailbox + native thread queue 投递，Close 用 event 唤醒并确定性 join；async failure
first-wins 且 single-delivery，未被 Update 消费的原始 native error 由 Close 在 join 后返回，重复 Close
幂等，析构兜底 no-throw 收口。`duct_test_startup_window_model` 22/22 通过，其中 9 个真实隐藏 HWND 的
`no_window` Win32 cases repeat-until-fail 20 轮通过，覆盖部分初始化失败、响应性、thread affinity、move、
sticky HRESULT、Update/Close 两条 error observation 与 RAII。该步骤切片绝不调用 ShowWindow，
也未进入产品路径。

步骤 5 已于 2026-07-21 通过：target-private backend 按技术 owner 拆为 WIC image、DirectWrite text 与
Direct2D compositor 三个单元；Create 只读取 100% selected tier，WIC cache-on-load 仅接受 PNG/JPEG 并
复核 decoded dimensions，未选 200%/400% tier 不预读。两个 TTF 各自建立 isolated process-private
DirectWrite collection，五段文本以显式长度和 `MB_ERR_INVALID_CHARS` 转成 UTF-16；D2D HWND target 固定
96 DPI source geometry，避免图片 metadata 引入 crop，initial full draw 纳入 handshake，snapshot update 只
恢复六个 retain-contents dirty slots 后重画 overlay。`D2DERR_RECREATE_TARGET` 只允许一次重建 + full redraw；
第二次失败以 sticky terminal 保留原 HRESULT。`d2d1` / `dwrite` / `windowscodecs` 仅 PRIVATE 链入
`duct_startup_presentation`，`duct_platform` 未受污染。自生成 PNG/JPEG/BMP、真实 TTF、missing/corrupt asset、
Unicode update 和 recreate fault seam 全部使用进程唯一临时 fixture；28/28 `no_window` cases 通过，最终
15 个真实隐藏 Win32 cases 各重复 20 轮共 300 次通过。当前仍不调用 `ShowWindow`；下一执行点是步骤 6
fixed-slot physical transform、drag、user-close-headless、reveal delay、DPI/multi-monitor 与 30 Hz activity。

步骤 6a 已于 2026-07-21 通过：新增不访问 Win32/文件系统的 pure physical resolver，冻结 800 × 450 DIP
design grid，以 64-bit integer policy 精确实现 `m/preferredQ/fitQ/smallQ/q`、双维 70% cap、严格
`16q × 9q`、signed desktop 居中和 `q <= 200`；density catalog 使用 lower-bound 选择第一个不低于物理
client 的 tier，额外 150% tier 无需改 API。规格表 7 个 sizing fixtures、双屏负坐标、fixed-slot transform、
zero-DPI/invalid/tiny work area 共 5 cases 通过，startup presentation target 在 MSVC 与 clang-cl `/W4 /WX`
下均编译。该子批尚未改 HWND/compositor，也仍不调用 `ShowWindow`；下一执行点是 cursor-monitor initial
placement、真实 DPI 获取、selected-tier WIC/D2D scale 与 `WM_DPICHANGED` transactional rebuild。

步骤 6b initial physical integration 已于 2026-07-21 通过：target-private Win32 monitor owner 优先选择
cursor monitor，失败时携 diagnostic 回退 primary；native thread 在目标 monitor 中心创建隐藏 1×1 HWND，
通过 `GetDpiForWindow` + signed physical work area 解析最终 layout，再以 `SetWindowPos` 应用并核对 client/
window bounds、monitor 与 DPI postcondition。compositor 只解码 resolved tier，完整 source 映射到 physical
client，六个 fixed slots 与 overlay 统一使用 `q/50` 变换；未选 tier 不预读。34/34 `no_window` cases 通过，
16 个真实隐藏 Win32 cases 各重复 10 轮共 160 次通过，MSVC 与 clang-cl `/W4 /WX` target 均编译。该子批
仍不调用 `ShowWindow`；`WM_DPICHANGED` transactional target/tier rebuild 尚未实现，是下一执行点。

步骤 6c transactional DPI rebuild 已于 2026-07-21 通过：`WM_DPICHANGED` 校验非零且一致的 X/Y DPI，
从 suggested bounds 解析目标 monitor/work area，并以 latest-wins 处理同步重入。compositor 先在 move-only
transaction 中按需解码新 tier；成功后才改 HWND geometry、resize D2D target 并创建 staged bitmap，所有
device resource 成功后才交换 live layout/image/bitmap，被替换资源保留到首次 full draw 返回。任一 prepare/
apply/commit/draw 失败都沿既有 first-wins terminal 关闭 presentation，不保留半更新可用状态。确定性 seam
覆盖 96→144 DPI 后 `q=75`/1200×675/2× tier 成功提交，以及 2× 文件缺失时保留原 WIC HRESULT 并 headless
收口；36/36 `no_window` cases 通过，18 个真实隐藏 Win32 cases 各重复 10 轮共 180 次通过，MSVC 与
clang-cl `/W4 /WX` target 均编译。仍不调用 `ShowWindow`；下一执行点是同 DPI monitor/drag、reveal delay
与 30 Hz activity。

步骤 6d delayed reveal 已于 2026-07-21 通过：reveal deadline 在 presentation lifetime 建立时由
`GetTickCount64` 冻结，native message loop 用有限 timeout 等待，不另建 timer thread、不 busy-spin；只有
live HWND/compositor/initial snapshot 齐备时才执行 `ShowWindow(SW_SHOWNOACTIVATE)`，显示失败复用既有
sticky terminal/headless 路径，到期前 Close event 优先且永不 show。target-private hidden factory 抑制真实
显示但保留同一 deadline/message-loop 路径，使测试不会弹窗或闪屏。38/38 startup presentation
`no_window` cases 通过，20 个 Win32 cases 各重复 10 轮共 200 次通过；MSVC 全量增量构建与 clang-cl
`/W4 /WX` target 均编译。下一执行点是 background safe-zone drag、同 DPI monitor 拖动后的归一化与
30 Hz activity。

步骤 6e native drag 已于 2026-07-21 通过：pure hit-region policy 从冻结的六个 fixed slots 和当前
physical layout 推导 `OutsideClient` / `Overlay` / `BackgroundDrag`，Win32 `WM_NCHITTEST` 只将背景映射为
`HTCAPTION`，overlay 保持 `HTCLIENT`，不散落第二套坐标常量。Windows 原生 move loop 结束后的
`WM_EXITSIZEMOVE` 在 native thread 查询实际 HWND bounds、目标 monitor/work area 与 DPI；target sizing/tier
不变时保留用户 origin 并更新 monitor/layout owner，policy 改变时复用现有 transactional reconfiguration，
意外 client resize 或 native 查询失败均 sticky terminal/headless。42/42 `no_window` cases 通过；22 个真实
隐藏 Win32 cases 各重复 10 轮共 220 次通过；MSVC 与 clang-cl `/W4 /WX` target 均编译。下一执行点是
30 Hz activity animation。

步骤 6f activity animation 已于 2026-07-21 通过：新增不访问 OS/文件系统/时钟的 pure
`StartupWindowAnimation`，由调用方单调毫秒值确定 400 ms 的 0..3 尾点、120 ms 不超前/不回退的事实
progress 插值，以及只位于 target fact 后一个未获得 gate interval 的低亮 pulse；`uint64_t` 合法 gate 在
presentation precision 中坍缩为零宽时不画不可见 pulse。下一 deadline 从绝对 epoch/interpolation phase
重新推导，迟到 wait 会跳过旧 sample，不累积漂移或触发追帧 burst。native message loop 在 reveal 后只将
snapshot、约 30 Hz activity/interpolation 和 idle 400 ms 变化送入现有 D2D overlay draw，不建 timer thread、
不 busy-spin；status snapshot 只拥有 base text，动态尾点由 presentation 单点拥有。47/47 `no_window`
cases 通过；其中 4 个 pure animation cases 固定全部时间/精度不变量，23 个真实隐藏 Win32 cases 各重复
10 轮共 230 次通过。长阶段 case 每轮至少 10 秒不更新 snapshot，消费 330 个有界 deadline draw，并在
中点完成响应探针与实际 native move/`WM_EXITSIZEMOVE` 归一化；测试 factory 全程抑制真实 show。MSVC 与
clang-cl `/W4 /WX` target 均编译。S1-D 的下一执行点是步骤 7 Linux typed `Unavailable` capability。

步骤 7 Linux capability 已于 2026-07-21 通过：Linux target 现在提供与 Windows 相同的
`StartupWindow` public symbols，但 `QueryCapability()` 稳定返回携带 Platform diagnostic 的 typed
`StartupWindowUnavailable`，误调用 `Create()` 也返回同一显式 Err；backend 不创建 native state/thread，
不读取或校验 startup assets，也不伪造可成功的 headless window handle。2 个 Linux-only cases 固定
capability variant、diagnostic code/subsystem/message/native-code absence 与 Create failure；GCC、Clang 均完成
target link，Linux startup-presentation 26/26 `no_window` cases 通过。下一执行点是步骤 8 machine-enforced
include/link boundaries。

步骤 8 dependency boundaries 已于 2026-07-21 通过：`check_include_boundaries.py` 对
`engine/platform/startup_presentation/**` 禁止 Application、editor/runtime product、`engine/ui`、全部
rendering、SDL backend/direct SDL 与 Dear ImGui include；`audit_build_graph.py` 对 CMake 冻结三条 link
contract：startup target 自身只能链接 `duct_core` 和审定的 Win32 compositor libraries，production consumer
只允许 `duct_editor_app` 且必须 PRIVATE，unit-test CMake 可直链；`duct_platform` 显式禁止
`d2d1`/`dwrite`/`windowscodecs`。checker 已进入 Linux CI build matrix 与 WSL full-verification script；7 个新增
正/反例 fixture 会实际注入非法 include、consumer、visibility、upper-layer/SDL dependency 和 native-library
leak，工具全套 166/166 cases 通过，仓库实扫 0 error/0 warning。下一执行点是步骤 9 protected Project
Manager DPI/visual contract gate。

完成门：注入一个 10 秒不发进度的假 startup work 时，窗口仍可移动/重绘且任务管理器不显示
Not Responding；关闭后无线程/COM/HWND 泄漏；CLI/PM 两条入口的 process/window DPI awareness 相同，
受保护 Project Manager 没有视觉/交互回归。

### S1-E — Product composition 与验收

改动：

- 新增 `editor-app/app/startup/editor_startup_session.*`
- 新增 `editor-app/app/startup/editor_startup_visual_spec.*`
- `editor-app/app/CMakeLists.txt`
- bootstrap/application deferred-readiness 接线
- `resources/engine/startup/editor/` 1x/2x/4x clean plate、独立 fonts + provenance
- architecture docs 与 `CODEBASE_REALITY.md`
- editor-app integration tests
- `tools/tests/test_editor_startup_assets.py`（尺寸、aspect、ICC/sRGB、hash、license/provenance 完整性）

按顺序执行：

1. 资产/provenance gate 通过后登记 bootstrap loose bundle；验证实际像素、sRGB、aspect、hash 与字体授权；
2. 用 product-owned `EditorStartupPalette` 构造 visual spec，不依赖当前 Editor UI theme；
3. session 观察 snapshot，映射产品文案并作为 native window 的唯一 snapshot producer；project subject
   先写 observer product model，再由紧邻 transaction emission 统一发布，不建立第二套 sequence；
4. Windows Editor 设置 `ShowAfterFirstPresentedFrame`，把 hidden typed Presented -> S1-0-proven
   `Show(NoActivate)` -> 后续 event-pump/resize settle -> post-show typed Presented -> Ready terminal close ->
   Activate 组合成唯一 handoff；任一步失败都不 Ready；
5. 接 delayed Splash reveal、Failed/Aborted terminal close 和 observer failure diagnostic；
6. 测 injected reveal extent drift 会保持 gate Running、走 resize/recreate 并等待 post-show Presented；如果
   重建/Present 失败才按原始 Err fail closed。surface generation 由 S1-0 backend probe/集成日志证明，
   不为此把 backend generation 泄漏进 platform public API；
7. 跑成功/失败/快速启动/Unicode/DPI/backend matrix；
8. 视觉对 oracle 验收，修正只允许发生在 visual spec/asset，不得侵入 platform engine；
9. 增加 repo-run asset-root test；明确记录当前无 install/package staging，禁止声称 installed distribution
   已完成；
10. 更新架构事实、生成图和 codebase reality。

步骤 1 已于 2026-07-22 通过：用户提供的 provisional clean plate 已按明确 provenance 导入为
3200 × 1800 lossless sRGB master，并由固定文件名生成 800 × 450、1600 × 900、3200 × 1800 三档
opaque 16:9 JPEG。master、runtime tiers、独立 JetBrains Mono/Inter 字体副本与 OFL 文本全部由
versioned `editor_startup_assets.json` 锁定实际尺寸、媒体类型、ICC profile SHA-256 与文件 SHA-256；
原始 2752 × 1536 JPEG 无嵌入 profile、居中裁切/重采样参数、用户提供的使用依据和未来 3200 × 1800
最终图替换政策均已显式记录。Pillow 12.1.1 generator 的第二次执行对 6 个生成/metadata 输出产生
0 个 hash 变化；标准库 checker 拒绝 hash、ICC、density、font/license 与 repo path 漂移。Windows 与
WSL 聚焦测试均为 7/7，Windows Python tools 全量为 175/175。当前只声明 repo-run bootstrap loose
bundle；install/package staging 继续明确为未实现。S1-D 的真实 150% Project Manager 人工 DPI/视觉门仍
保留，但没有 checked-in preview baseline，也不以旧图作为实现输入。

步骤 2 已于 2026-07-22 通过：`editor_startup_visual_spec.*` 成为 800 × 450 DIP client、固定文字/进度
slots、100/200/400 density loose paths、JetBrains Mono/Inter 路径、120 ms reveal delay 与
`EditorStartupPalette` 的单一产品构造点。该实现只接收 bootstrap 已解析的 absolute physical engine
resource root，不依赖已挂载 VFS、DGUI、Workbench 或 Editor UI theme；相对/空 root fail closed。新增
3 个产品单测锁定全量 asset catalog、geometry、palette、typography、placement 与 delay；MSVC Ninja target
编译通过且 3/3 cases 通过，build-graph audit 与 include-boundary scan 均为 0 error/0 warning。测试未创建
或显示任何 native window。

步骤 3 已于 2026-07-22 通过：`EditorStartupSession` 先以 sequence 0 创建产品 bootstrap snapshot，再把
observer 交给 `StartupTransaction::Create()` 原样发布 sequence 1 起的快照；observer 是 native window 的
唯一 snapshot producer。session 只保留 observer-owned product model 的 `weak_ptr`，manifest 名称更新受
owner-thread 约束且不直接写 window、不自增 sequence，下一次 transaction emission 才统一发布 Unicode
subject。gate 文案按 frozen plan 预验证并持有 owned copy；总进度与真实 local rational 精确组合，portable
三 limb 算法避免依赖 compiler-specific `uint128`，确实无法装入 presentation `uint64_t` contract 时显式
记录 observer diagnostic 并转 headless。capability/Create/update/terminal-close failure 均不改变真实 startup
transaction；presentation capability/render failure 继续转 headless；Ready/Failed/Aborted terminal
全部同步 close exactly once。17 个无窗口 session cases 覆盖 PM/CLI 文案、0→1 sequence、subject 单一发布、
local fraction 极值、failure detach、headless capability、terminal 与跨线程拒绝；MSVC Ninja target
编译且 17/17 通过，既有 transaction/gate/visual-spec 合并回归为 43/43。build-graph 与 include boundary
仍为 0 error/0 warning。

步骤 4 的 bootstrap composition 切片已于 2026-07-22 通过，完整 deferred handoff 终态门仍在进行：
coordinator 对 CLI 与 Project Manager 两条 workspace 候选路径统一在 manifest validation 前创建
`EditorStartupSession`，production factory 只使用 bootstrap 已解析的 physical engine resource root 构造
visual spec，并分别发布 `CommandLine` / `ProjectManager` action。manifest 验证成功后，真实 `Project.name`
先更新 observer product model，再由 validation complete 的 transaction emission 统一发布；验证失败与
workspace typed startup failure 继续走既有 terminal/recovery 语义。presentation capability、update 与 close
diagnostic 被显式 drain + warning 后继续 headless，不改变 startup transaction。新增/扩充 bootstrap tests
证明 CLI/PM source、Unicode-ready manifest subject、sequence 1—3、1/18 progress、validation failure terminal
close exactly once；bootstrap 22/22，transaction/gate/visual-spec/session/bootstrap 合并回归 65/65，且
build-graph audit、include-boundary scan、`git diff --check` 全部通过。以上测试均未创建或显示 native window；
`RunEditor` 的 successful-Application-run 分类接受 unmanaged、`Ready`、显式 `Aborted`，以及携带 pending
abort reason 的 `Planned` / `Running` 两阶段取消返回；没有 pending request 的 `Planned` / `Running` 或已经
`Failed` 仍返回 product invariant `Err`，不能伪装成普通 user exit。该判断位于真实 `RunEditor` 返回口。
startup 组合回归 71/71、editor-app 全标签 235/235、MSVC Ninja Debug 全量增量构建 68/68 通过；
editor-app 对 `startup-presentation` 的真实 CMake 依赖已登记进 architecture front-matter 并重新生成
ArchMap，build-graph、include-boundary、ArchMap source check 与 9/9 ArchMap tests 均通过。
正式 Application GPU integration 现以真实临时 `.ductproj`、expected ProjectId、backend config、完整
Application + test-render-path + handoff gate plan 启动；test render path 在 factory 内耗尽自己的 writer，
每帧通过 FrameGraph 向 acquired primary target 提交合法 clear-to-Present pass。Vulkan 与 D3D12 两条路径
均证明 factory/首个 Tick 时 Window 仍 hidden，transaction 只能在后续 visible Present 后 terminal `Ready`
一次，下一 Tick 观察到 Window visible 后才自动请求退出；实际 RHI backend 与 SDL surface intent 仍分别
锁定 Vulkan/`SDL_WINDOW_VULKAN` 和 D3D12/non-Vulkan。MSVC+Ninja 显式启用 GPU gates 后，两条 deferred
handoff cases 各 1/1、既有 backend-selection cases 2/2 通过。测试窗口为短时 320 × 200 真窗口；该证据
关闭了步骤 4 的自动双 backend Application handoff gate，但不替代正式 Editor + Splash 的人工视觉 oracle、
焦点/黑白帧观察与 150% Project Manager gate。

步骤 5 已于 2026-07-22 通过自动组合门：visual spec 的 120 ms reveal policy 现在由 session factory seam
锁定为不改写地交给 presentation owner；native hidden-window case 证明 deadline 前 terminal close 保持
`Waiting` 且从未尝试 native Show。session 18/18 cases 同时锁定 `Ready`/`Failed`/`Aborted` terminal update +
close exactly once，以及 capability/Create/update/terminal-close failure 只产生
一次可 drain diagnostic、不改变真实 transaction。组合定向回归 19/19 通过，其中 native case 使用受抑制的
hidden HWND，未显示 Splash。正式产品快速启动后的 Workspace focus 仍属于第 18 节人工 gate，不由该自动门代替。

步骤 6 已于 2026-07-22 通过：正式 Application GPU integration 在首次 visible Tick 把真实 Workspace
从 320 × 200 改为 384 × 240，Vulkan 与 D3D12 都证明旧尺寸 Presented 不能 terminal，下一 Tick 仍观察到
transaction 未 Ready；Application 消费 resize、通知 backend 重建 primary presentation target，并在 acquired
target 确认为 384 × 240 且再次 Presented 后才 Ready。双 backend 基本 handoff + extent-drift cases 共 4/4
通过。pure state-machine extent/pending-resize case 与 tracked Present failure case 2/2 通过；后者额外锁定原始
`BackendFailure`、`mock present failed` message 和 Application context，失败不被假 Ready 或泛化错误吞掉。
surface generation 不泄漏进 platform public API，surface-stable reveal 的 backend-private 证据仍以 S1-0 clean
baseline ledger 为准；本次结果同样只认证当前记录环境，不外推所有 Windows 设备。

步骤 7 已于 2026-07-22 通过自动矩阵：新增 Windows-only product-native integration target，从 repo-run
engine resource root 构造正式 visual spec，并以 executable Per-Monitor V2 manifest、真实 WIC/DirectWrite/
Direct2D hidden HWND 解码产品 1x/2x/4x JPEG 与两套产品字体。它先在 96 DPI 绘制英文
Unicode（重音拉丁字符）+ emoji snapshot，
再通过有序 native-thread barrier 依次提交 144/192/288 DPI，锁定 800 × 450/1x、1200 × 675/2x、
1344 × 756/2x、2400 × 1350/4x 布局与 density tier；测试 factory 始终 suppress reveal，不显示窗口。
成功/失败/快速/Unicode/DPI 矩阵 CTest 59/59、asset checker 7/7 通过；同一工作树上步骤 6 的 Vulkan/
D3D12 backend + handoff/extent-drift 真窗口矩阵 4/4 通过，总计 70 个定向自动 case。该矩阵证明产品资源
可被 native owner 消费，不替代步骤 8 的正式可见 Splash 视觉 oracle 或第 18 节人工焦点/黑白帧 gate。

步骤 9 已于 2026-07-22 通过：product-native integration 不再直接注入 bundle 子目录，而是从当前 checkout
的 `config/engine.toml` 调用真实 `ResolveEditorProductResourceRoot()`，断言 canonical 结果恰为 repo
`resources/engine`，再沿正式 visual-spec/native-window 路径完成实际解码与绘制；定向 test 1/1 通过。
全仓 CMake 当前仍无 `install()`/CPack/package staging 路径，`resources/engine/README.md` 与 startup bundle
README 已明确只关闭 repo-run availability；因此 installed distribution readiness 仍未实现，也不得对外宣称。

步骤 10 已于 2026-07-22 通过：`startup-presentation.md`、`editor-app.md` 与
`CODEBASE_REALITY.md` 已按真实 owner 路径同步为 bootstrap resource-root + `EditorStartupSession` → native
presentation，以及并行的 `StartupTransaction` → Application → EditorRenderPath → deferred handoff；
presentation failure 只转 headless diagnostic，Ready 仍只来自 Application 的 typed matching Present。
`12-application.md` 复核后已准确描述同一 readiness owner 与双 backend extent-drift 证据，无需为本批制造
重复修改。现实快照按 `Measure-Object -Line` 重算：engine 121,381 LOC/777 files、application 4,626 LOC、
editor-app 12,899 LOC、tests 87,562 LOC，全口径 240,847 LOC/1,270 files，测试源码 358 files。
`archmap check`、`archmap generate`、`archmap check --generated` 全部 clean，ArchMap 9/9 tests 通过；本批未改
front-matter，因此生成图零差异。include/UI architecture boundaries、build-graph audit 均 0 error/0 warning，
startup asset checker 7/7、产品 bootstrap/session/visual/native/DPI 的无窗口 CTest 45/45、
`git diff --check` 通过。最终可见 Splash 视觉/focus/黑白帧、真实 150% PM 和 installed staging 继续明确开放。

S1-E 最终统一工程验证已于 2026-07-22 在最终实现状态上通过：

- Windows `debug-msvc-vcpkg-ninja` 带 `DUCT_BUILD_LABS=ON` 重新配置与完整构建通过；
  与该 build tree 严格匹配的 `debug-msvc-ninja-no-benchmark` 为 2918/2918 通过，
  1 个 D3D12 case 按测试自身前置条件 Skipped，无 Failed。旧 `build/debug` 不是本次 Ninja
  构建目录，不得再用 `debug-no-benchmark` 作为该构建的通过证据。
- include boundary、build-graph audit、error policy 与 UI architecture boundary 全绿；startup asset
  checker 验证 8 个 bundle 文件；Python tools 175/175、ArchMap 9/9、`git diff --check`
  通过。ArchMap source/generate 已 clean，generated freshness 在生成物提交后执行。
- WSL GCC 13.3.0 与 Clang 18.1.3 均以同一条 `-Compiler both` 流程 exit 0：每套主测试
  2699/2699，integration 26/26；Linux 上无原生 multi-viewport 环境的 Windows-only cases 依能力
  前置显式 Skipped，未冒充支持。
- 产品/lab C++ 源码的 Han 字符扫描为零；Splash 内置文案只有英文。Unicode
  自动门使用重音拉丁字符和 emoji，不把中文写入产品文案。

以上关闭第 21 节完成定义中的工程 build/test/checker/WSL 部分，但不替代步骤 8 的最终可见 Splash
视觉 oracle、第 18 节 Editor + Splash focus/黑白帧手工 gate、真实 150% Project Manager gate、尚未存在的
install/package staging，以及用户后续提供的最终 3200 × 1800 clean master 替换。

完成门：自动测试、两条 backend 手工 gate 和视觉 gate 全部有证据。

## 16. 测试矩阵

### 16.1 Startup contract

- 空 plan、空 ID、重复 ID 拒绝；
- 非 ASCII/lower-snake dotted ID 拒绝；module gate constant 同时被 plan 与真实执行点引用；
- 越序 begin、重复 complete、无 active update、非法 fraction 拒绝；
- Succeeded/Recovered 增加一个 completed gate；Failed 不前推；不适用条件在 plan Create 前排除；
- 无 active gate 时 snapshot 的 `activeGate` 为 empty，不存在“空 ID + 伪 state”的非法组合；
- snapshot strings 离开调用栈仍有效；
- sequence 单调，旧 snapshot 被 presentation 丢弃；
- project subject 更新只修改 observer product model，由下一条 transaction snapshot 统一发布；session 直接
  写 native window 或自增第二套 sequence 的测试必须失败；
- transaction Create 后无法按 manifest/config/runtime discovery 插入 gate；预建 owner umbrella gate 可接收
  detail/local progress；
- observer error 被记录且只解绑一次；
- 无 local progress 时停在 gate 边界；有真实 fraction 时只推进当前 gate 区间；
- 最终 startup-handoff gate 完成前小于 100%，完成后恰为 100%，终态后上报拒绝；
- `Ready`/`Failed`/`Aborted` 互斥；普通 callback 不 join，terminal callback 一次 close/join；
- product text catalog 对 frozen plan 全覆盖，unknown ID 在 session Create 失败；
- writer 的 unknown/non-contiguous/overlap/duplicate segment 签发、cross-segment/foreign-active mutation、
  exhausted reuse 全部拒绝；
- Application 与 session 的 shared lifetime、terminal reset、writer weak-control expired fail-closed、editor
  segment factory-return exhaustion 和 RenderPath/Workbench 无 runtime escape。

### 16.2 Bootstrap/application

- PM request validation failure 回 PM 且保留 origin/project ID/error；
- Application 已构造且 Workspace 已 Show 的 pre-ready failure，trace 顺序必须是 capture error -> destroy
  Workspace/Application -> Fail/close Splash -> create PM；任何先关 Splash 的顺序失败；
- pre-ready `StartupFailed` shutdown 不写 editor settings/layout；normal exit 仍按现有 contract persist，且
  Workbench API 只认识 neutral persist/discard policy，不认识 StartupTransaction；
- bootstrap 后 manifest ProjectId 改变，在 app reload 点失败；
- legacy config 缺 backend 字段仍选择 Vulkan；`vulkan`/`d3d12` 映射正确，未知值与 disabled D3D12
  显式失败且不 fallback；Window surface intent 与实际 RHI backend 一致；
- Application/Create、shader、scene 任一点失败均带正确 gate ID；first-Tick UI/layout/present/show 失败
  统一绑定 `workspace.complete_startup_handoff`，原始 Error context 保留子系统原因；
- 缺失 startup scene 为 Recovered，损坏现存 scene 为 Fatal；
- layout missing/corrupt 由既有 owner 记录恢复 diagnostic，最终 umbrella gate 可 Succeed；不得伪造一个
  gate-level Recovered；DGUI invariant failure 为 Fatal；
- acquire-time out-of-date 返回 `RenderFrameNotPresented(PresentationUnavailableBeforeSubmission)`，完成无提交
  lifecycle cancel、finalized UI discard，且 batch Inactive 时不调用
  `RHIDevice::AbortPresentationBatch()`、不发送 Ready；任一 cleanup
  failure 返回保留 unavailable context 的 Err；present-time out-of-date 返回
  `RenderFrameNotPresented(PresentationOutOfDateAfterSubmission)`，完成 GPU retirement 且不发送 Ready；下一帧
  typed Presented 才允许继续；
- acquire NotReady/Timeout 同样是 pre-submission unavailable，保持 gate Running 并走有界 pacing，不
  busy-spin、不回 PM；
- 所有 `BeginPresentationBatch()` 消费方都 unwrap + exhaustive 处理 batch/target
  acquired/unavailable；只检查 outer `Result::IsOk()` 后继续 command recording 的 source audit 为零；
- D3D12 `S_OK`/`DXGI_STATUS_OCCLUDED`/未知 success status 分类互异；occluded 保留提交进度但
  不进入 Presented，未知 status 进 tracked failure；三类 status 的 back-buffer-index bookkeeping 分别有
  contract test；持续 occluded 的 product loop 有 CPU-pacing test，不 busy-spin、不按次数变 fatal；Vulkan
  `VK_SUCCESS -> Presented`、
  `VK_SUBOPTIMAL_KHR -> Presented + recreate`、`VK_ERROR_OUT_OF_DATE_KHR -> NotPresented + recreate`，
  且 backend-private `Present()` 不再把最后一项压成 `Result<void>::Ok`；
- primary `PresentedTarget` 携带该次非零 target extent；Application 只从 outcome 映射，不能用 Window、layout 或
  Present 后查询替代；
- primary target info 的 WindowId 必须等于 Application primary WindowId；两个句柄分别有效但绑定不一致
  是创建/上下文 invariant Err；
- S1 pre-ready request set 恰好只有 primary target；aux target outcome 不能推进
  `workspace.complete_startup_handoff`；
- hidden prepared Present 成功但 required Show 失败不发送 Ready；Show 成功也必须再经过后续 event pump，
  post-show Presented 且 extent/current framebuffer 相等、无 pending resize 后才发送一次 Ready；
- Workbench persisted placement 在 RHI 创建后改变 framebuffer 时，旧 extent 的 Presented 不 Ready；resize
  提交并在新 extent 再次 Presented 后才继续；
- reveal 改变 client/drawable extent 时不发送 Ready；Application 消费事件、重建并等待 post-show
  Presented，重建/Present 失败才上传真实 Err；S1-0 未证明 backend surface-stable 的机制不得启用；
- pre-ready 多帧只处理 lifecycle event；普通键鼠/action 与 fixed simulation count 保持 0，Ready 后首帧
  不补跑等待时间；
- Ready 前 Quit/聚焦 Splash 后 Alt+F4 -> cancellation request -> Application teardown -> Aborted + user exit，
  不回 PM；
- Ready 后 runtime error 不回 PM；
- CLI 使用同一 gate plan 与 expected identity；pre-ready failure 进入 PM，但无伪造 workspace recovery。

### 16.3 Native presentation

- invalid background/font/fixed layout geometry 返回明确 Err；
- image variant 空/重复/乱序 metadata 返回明确 Err；repo checker 覆盖全 catalog 的尺寸/色彩/hash/license；
  runtime 只解码当前 tier，DPI 切 tier 才按需解码下一档且仍复核实际像素；未来增加密度档不改 public struct；
- producer 快于 consumer 时只渲染最高 sequence；
- 非法 UTF-8 的初始/更新 snapshot 显式失败；Unicode 转换不借用 filesystem path codec；
- Create failure handshake 无悬挂 thread；Close 首次 join、重复 Close 幂等 Ok、显式 Close 后 Update
  明确失败；用户 Close 只发出 startup cancellation request，窗口保持响应直到上层 terminal close；
- native `EndDraw` 等异步 failure 是 sticky：下一次 Update 或 terminal Close 精确保留原始 HRESULT，且 Close
  返回错误前仍完成 join/HWND/COM 收口；
- 10 秒无 snapshot 时窗口持续响应；
- 背景安全区可拖动；用户主动聚焦后 Alt+F4 取消整个启动，资源清理后正常退出且不回 Project Manager；
- reveal delay 内 Ready 时窗口从不 show；
- Unicode 项目名不乱码、不按 UTF-8 byte 截断；
- 100%/150%/200% DPI 与双显示器负坐标定位正确；
- 800 × 450 DIP design geometry 在 1366 × 768 到 4K fixtures 上保持小型首选尺寸；4K/100% 仍为
  800 × 450，不按显示器面积放大；高 DPI 优先按 DPI 等比放大，但任一维不得超过 usable work area
  的 70%，空间不足时等比缩小；
- `q <= 50` 选择 1x、`50 < q <= 100` 选择 2x、`q > 100` 选择 4x；缺档、错误尺寸、
  非 sRGB metadata 均显式 presentation failure + headless diagnostic；
- 背景无 crop/拉伸，文字与进度保持 design anchor；
- editor manifest 在首个 HWND 前建立 Per-Monitor V2；CLI/PM 下 Splash、PM、Workspace 的 effective
  awareness 一致，presentation/SDL 不晚改 process mode；
- Linux 返回 Unavailable diagnostic，Editor 仍可启动。
- target-link audit 证明 WIC/DirectWrite/Direct2D 只属于 `duct_startup_presentation`，不污染
  `duct_platform`；repo-run bootstrap bundle 完整，installed-package readiness 明确未声明。

### 16.4 Backend/first-frame matrix

Windows 至少覆盖：

| Backend | product config selection | deferred create | prepared Present before Show | post-show visible Present | ready close/focus |
|---|---|---|---|---|---|
| Vulkan | 必须通过 | 必须通过 | 必须通过 | 必须通过 | 必须通过 |
| D3D12 | 必须通过 | 必须通过 | 必须通过 | 必须通过 | 必须通过 |

任一 backend 未闭合，S1 不得标记完成。

## 17. 验证命令

依赖变化时先从仓库根目录执行：

```powershell
.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows
```

默认 Windows 构建与定向测试：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R "duct_test_(startup_transaction|editor_bootstrap|startup_window|application_render_path|engine_config|rhi_frame_resource|rhi_bind_groups|vulkan_swapchain_status|d3d12_present_status)"
```

完整非 benchmark 回归与静态边界：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
python tools/check_include_boundaries.py --root .
python tools/build_test/audit_build_graph.py --root .
python tools/check_error_policy.py --root .
python tools/check_ui_architecture_boundaries.py --root .
python -m pytest tools/tests tools/build_test/tests -q
git diff --check
```

架构文档/front-matter 更新后：

```powershell
archmap check
archmap generate
archmap check --generated
python -m pytest tools/archmap/tests -q
```

Linux contract/portability：

```powershell
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

若 console script 不可用，按仓库规则改用 `python -m archmap.cli`。Ninja 只有实际失败或在本 session
中无输出卡死时才按 AGENTS 规定回退 clang-cl+Ninja；不得改用其他生成器。

## 18. 手工验收 gate

每条 gate 只有一个动作和一个二元结果：

1. **正常启动：** 从 Project Manager 打开一个已知有效项目。通过条件：看到居中的小型动态
   Splash，项目名/gate/进度真实更新；Workspace 先在 hidden 状态 typed Present，再 Show，并在 show 后
   新一帧 typed Present 且 extent 收敛后 Splash 才消失。期间没有黑/白 Workspace 窗口闪现。否则失败。
2. **Shader 阻断失败：** 临时让测试副本的 required shader package 无效后从 PM 打开。通过条件：
   不留下 Workspace 窗口，返回 PM 并显示绑定 `editor.load_shader_packages` 的持久错误，启动前后的
   editor settings/layout hash 不变。否则失败。
3. **长阶段响应：** 用测试 seam 让一个真实阶段阻塞 10 秒且不发 sub-progress。通过条件：Splash
   可移动、可被系统重绘且不显示 Not Responding。否则失败。
4. **快速启动：** 使用 reveal-delay 测试 seam 在 120 ms 内 Ready。通过条件：Splash 从未出现且
   Workspace 正常得到焦点，没有人为延迟。否则失败。
5. **Unicode：** 打开 manifest name 同时含重音拉丁字符与 emoji 的测试项目。通过条件：文本未乱码、未按
   字节截断，项目身份仍由 ProjectId 而非显示名决定。否则失败。
6. **双 backend：** 分别用正式 `[rendering] backend` 配置以 Vulkan 与 D3D12 打开同一项目。通过
   条件：实际 RHI backend 与配置一致，且两者都完成 deferred create/prepared-Present-before-Show/
   post-show-Present/focus 链路。若只能在 lab 运行 D3D12，此 gate 失败。
7. **Acquire out-of-date：** 用 unit/integration seam 让首次 acquire 返回 swapchain out-of-date、下一次
   acquire/render 为 Presented。通过条件：第一次返回
   `RenderFrameNotPresented(PresentationUnavailableBeforeSubmission)`，完成无提交 cleanup、不关闭 Splash、
   不 Show；后续满足完整 handoff 才 Ready。否则失败。
8. **Present out-of-date：** 用 unit/integration seam 让首次提交后 Present 返回 swapchain out-of-date、
   下一帧 Presented。通过条件：第一次返回
   `RenderFrameNotPresented(PresentationOutOfDateAfterSubmission)` 并完成 GPU retirement，不关闭 Splash、
   不 Show；后续满足完整 handoff 才 Ready。否则失败。
9. **4K 尺寸：** 在 3840 × 2160、100% DPI 显示器启动一次。通过条件：Splash client 仍为
   800 × 450 物理像素并居中，不按 4K 工作区放大。否则失败。
10. **高 DPI 小窗口：** 在 1920 × 1080、200% DPI 启动一次。通过条件：client 为 1344 × 756
   physical 或更小、保持 16:9，任一维不超过 usable work area 70%。否则失败。
11. **Surface-stable reveal：** 在 probe 与正式 Editor 各记录 reveal 前后的 client/drawable extent 和
    surface generation。通过条件：两套 backend 都不变且首个可见 Workspace 已是标记色帧。否则失败。
12. **进程 DPI：** 分别由 PM 和 CLI 打开 Workspace，读取 Splash/PM/Workspace effective awareness。
    通过条件：首个 HWND 前已是 Per-Monitor V2，所有窗口一致。否则失败。

## 19. 停手条件

遇到下列任一项，停止对应实施单元并报告，不得用本地 shortcut 绕过：

1. 没有无动态文字的 3200 × 1800 clean master、800/1600/3200 三档 bootstrap runtime asset，或无法写清
   provenance/license/derivation parameters；
2. Vulkan 或 D3D12 不能在 probe 证明的 deferred-window 机制下完成 present-before-show，或 reveal
   会改变 drawable extent/surface generation；
3. 无法让 backend acquire/present native result -> per-target RHI outcome -> Application frame
   transaction 三层返回诚实的 typed acquired/unavailable/Presented/not-present 与该次 Presented extent，只能从
   `Result<void>::Ok`、`FAILED` 的反面、事后 extent 查询或 Editor UI 状态猜测；
4. 需要修改 Project Manager 视觉、custom chrome 绘制或 Workspace UI 才能继续；
5. 需要把 transaction 放入 `EngineContext`、传给 RenderPath/Workbench、做成全局 singleton/generic
   callback registry，或让 RenderPath/Workbench 把 create-only writer 带进 Tick；
6. 需要把 tool-side Asset Database 链进 editor/runtime；
7. 需要把 shader/pipeline owner 上移到 Application adapter；
8. 失败等级无法由当前代码/架构证据决定，且两个方向会形成不同产品契约；
9. 只能通过 silent fallback、假百分比、sleep、黑窗或烘焙文字图达到演示效果；
10. 未提交工作与目标文件重叠，无法确认用户改动边界。
11. D3D12 只能在 direct-RHI lab 运行，正式 Application 无法选择它，或 Window surface intent 与实际
    backend 不一致；不得把 lab 证据算成产品 parity。
12. 需要把 WIC/DirectWrite/Direct2D 链进 `duct_platform`，或让 `duct_startup_presentation` 依赖当前
    DGUI/Workbench/theme 才能继续。
13. 实施者准备宣称 packaged distribution 完成，但仓库仍无 bootstrap asset staging/install owner。
14. 无法在首个 HWND 前由 editor executable manifest 建立 Per-Monitor V2，或该变化导致受保护 Project
    Manager visual/interaction contract 漂移；不得晚调 process DPI API，也不得更新 baseline 掩盖回归。
15. S1-C 只能落一个仍隐含 single swapchain 的临时 RHI v3，无法与 M1-B 的
    PresentationTarget/Batch contract 原子闭合；不得先合入后承诺再升 v4。
16. 需要把 Loading HWND 登记为 SDL WindowId、ImGui viewport 或 RHI presentation target 才能继续；
    说明 owner 边界已被破坏。

## 20. 文档更新

实施完成时至少更新：

- `docs/architecture/05-infrastructure/12-application.md`：startup observer、Immediate/deferred readiness
  state machine、prepared/show/visible-present boundary、typed frame completion、expected ProjectId、factory
  create context、shutdown disposition；并修正当前文档“render error usually
  aborts only current frame”与 `game_loop.cpp` 实际向外返回 Err 的漂移；
- `docs/architecture/01-core/03a-rendering-rhi.md`：explicit PresentationTarget、
  typed BeginPresentationBatch/per-target submit outcome、Presented extent、native-result mapping、
  `kRhiApiVersion = 3` 与 common submission/presentation 语义；
- `docs/architecture/01-core/01-platform.md`：WindowId/registry（由 M1-A 共同落地）、
  Window initial/current visibility、surface intent、Show 只证明 platform visibility/activation；继续声明
  `duct_platform` 零渲染逻辑；
- 新增 `docs/architecture/05-infrastructure/startup-presentation.md`（最终目录按 `docs/README.md` 与
  ArchMap layer/target truth 确认）：独立 target、依赖、thread/COM/backend/sticky-async-failure contract；
- `docs/architecture/05-infrastructure/editor-app.md`：startup session、typed outcome、PM recovery；
- `docs/architecture/CODEBASE_REALITY.md`：只登记实际落地能力，继续声明 Asset DB/plugin/cache/compiler
  等未实现项；
- `resources/engine/startup/editor/README.md`：bootstrap 视觉/字体资产 provenance 与 loose-bundle contract；
- 若 architecture front-matter/target ownership 变化，按 archmap 流程更新生成产物。

## 21. 完成定义

S1 只有同时满足以下条件才完成：

1. 首版 18 个真实 gate 的顺序、失败政策与 owner 有自动测试；ID/产品 label 分离，消费方不依赖固定
   index/count，没有拍脑袋权重；
2. `workspace.complete_startup_handoff` 是唯一 Ready gate，且 one-shot；Immediate policy 需要 typed Presented，
   deferred policy 需要 hidden prepared Presented + Show + 后续 event-pump/resize settle + post-show typed
    Presented。primary target out-of-date 的外层 Ok、presented/current framebuffer mismatch 或 reveal extent drift
   都不会拿旧帧 Ready；
3. Vulkan/D3D12 的 native result -> primary target outcome -> frame completion 映射有纯 contract test 与真实
   GPU/window 证据；acquire unavailable 与 post-submit not-present 的 cleanup/retirement 不混淆，Presented
   原子携带 extent，occluded/deferred 不被称为 Presented；public RHI contract version 已升到 3，且全仓
   无仅凭 BeginPresentationBatch outer Result 推断 primary acquired 的调用点；
4. pre-ready retry 不投递普通 Editor input/action、不推进 simulation，Ready 后不补跑 startup elapsed time；
5. PM/CLI transaction-scoped pre-ready failure 回 PM，且严格先销毁 partial/full Workspace/Application、再
   Fail/关闭 Splash、最后创建 PM；只有真实 PM request 携 recovery，post-ready error 保持 fatal；
   process-bootstrap prerequisite 保持 top-level Err；
6. ProjectId 在 Application reload 点再次核对；
7. Windows Splash 首选 800 × 450 DIP 且任一维不超过 usable work area 70%，使用独立 bootstrap bundle
   的 1x/2x/4x clean plate + 动态 runtime overlay，可移动且线程持续响应；
8. Vulkan/D3D12 通过正式 config/backend/surface-intent 链完成 deferred-window prepared-Present-before-Show
   与 post-show visible Present；
9. `duct_startup_presentation` 独立且 `duct_platform` 无 WIC/DirectWrite/Direct2D；
10. editor executable 在首个 HWND 前建立 Per-Monitor V2；CLI/PM/Splash/Workspace 一致，且受保护 PM
   visual/interaction contract 无漂移；
11. Linux 显式降级且不影响启动事务；S1 不声称未验证的 Linux deferred-show；
12. 完整 build/test/checker/WSL 验证通过，或未运行项有精确阻塞说明；
13. 架构文档与 CODEBASE_REALITY 同步；
14. 没有触碰 Track W 受保护 UI，也没有声称未实现的 preload/cache/plugin/packaging 能力。
15. S1-C 与 M1-B 共用 explicit target/batch RHI v3；S1 primary-only 路径是 one-target batch，没有
    临时 single-swapchain v3。
16. multi-viewports 在 S1 Ready 前保持 Disabled；Loading 不属于 Platform registry、ImGui viewport 或
    RHI presentation target。
17. 完整 `StartupTransaction` 只存在于 session/Application authority；bootstrap/application/editor owner
    通过互不重叠的 frozen-segment `StartupGateWriter` 报告 gate，RenderPath/Workbench 无 terminal 权限、
    不保活 transaction/native resource；gates 13-17 writer 不逃逸 factory，只有 gate 18 writer 可暂存在
    Application-private pre-ready state，并在 startup terminal reset。
18. `docs/reference/startup-handoff-probe-baseline.md` 记录完整机器/driver/capability fingerprint、可复跑命令
    与原始 artifact provenance；S1-0 准入结论只覆盖已验证环境，环境或 presentation policy 改变后重跑。
