# Editor 启动链路与 Workspace v2 宏观计划

Status: Track S + Track M engineering implementation and unified automated verification passed;
visible/manual user acceptance remains; Track W remains withdrawn for a separate Editor UI plan
(2026-07-22)

Date: 2026-07-20

Baseline branch: `main`

Baseline commit: `b2c430e0f0ae08b0d9580e42f745163ac27e0a4d`

Executable specs:

- `docs/plans/batch-s1-editor-startup-loading-spec.md`
- `docs/plans/batch-m1-platform-multi-window-foundation-spec.md`

## 0. 2026-07-22 执行快照

- Track S 的产品实现与自动门已收口；仍需用户人工裁决最终可见 Splash、focus、
  黑/白帧、真实 150% Project Manager 和最终 3200 x 1800 clean master 替换。Splash
  内置文案只有英文，当前没有产品本地化。
- Track M 的 M1-0→M1-E 工程路径已收口；Windows Vulkan/D3D12 各 100 次 scripted
  detach/redock 后 aux Window/target/ticket 归零。当前 Editor/Project Manager 继续明确
  `MultiViewportPolicy::Disabled`；人工验收只在 engine-only `multi_window_lab` 执行。
- 最终自动证据：Windows 2918/2918（1 个按前置 Skipped）；Python tools 175/175 + ArchMap
  9/9；WSL GCC 与 Clang 各 2699/2699 + integration 26/26；静态架构/错误策略/资源门全绿。
- 统一人工入口：`docs/engineering/editor-startup-multi-window-manual-test-runbook.md`。

## 1. 审查结论

宏观方向成立，但原稿不能直接执行。问题不在“要不要做 Loading”，而在于原稿把若干尚不存在的
能力写成了现状，并把 UI 展示、启动事务和未来扩展混成了一个接口。修正后的结论是：

1. **本计划只做 Track S + Track M 的基础设施，不做 Track W Editor UI。** Track S 建立启动事务、
   Loading presentation、首帧交接和失败回 Project Manager；Track M 建立 SDL3 多原生窗口、RHI
   多 presentation target、Application 路由和 ImGui multi-viewports adapter。当前不制作、不改造
   Workspace panels、dock layout、toolbar 或视觉。
2. **Loading 是启动事务的观察者，不是模块加载器，也不是当前 Editor UI 的外壳。** `Application`、
   `EditorRenderPath` 和当前 `EditorWorkbench` 继续拥有真实初始化顺序与资源生命周期；进度层只接收
   事实事件，不能重排、跳过或执行初始化。未来 Editor UI 全量重做时，只替换 readiness gate 内部，
   不改 Loading public contract。
3. **参考 UE 的是边界，不是自由发挥尺寸。** 官方 UE contract 是独立 platform splash：可
   show/hide、替换图片、更新启动文字；UE 5.4 release note 还明确了 Editor Splash 可移动并显示
   module loading progress。官方没有规定强制像素尺寸。Duct 首版因此采用小型、居中、可移动的
   800 × 450 DIP 首选窗口；绝不默认占满 88% 工作区，更不是全屏启动遮罩。
4. **Windows Splash 首版必须自持窗口线程。** 主线程回调里 pump GDI 的方案会在单个长阶段内
   冻结，不能作为工业级首版。Splash 不依赖 SDL 主窗口、RHI、DGUI 或 ImGui。
5. **完成边界必须由 typed `Presented` 证明。** 当前 `RenderOneFrame() -> Result<void>` 在
   swapchain out-of-date 时也会返回 `Ok`，但该帧没有 present；因此不得把 `Ok` 当作 Ready。S1 必须先
   让 product frame transaction 返回带实际 presented extent 的 `Presented` / 带原因的
   `NotPresented(reason)` typed outcome。Immediate policy 要求 extent 与当前 framebuffer 相等；Windows
   deferred policy 还必须完成 hidden prepared Present -> Show -> 后续 event/resize 收敛 -> post-show
   visible Present，之后才 Ready。
6. **typed `Presented` 必须先在 RHI 边界诚实。** 不能只在 Application 外面换一个 enum；
   S1-0/S1-C 必须审计 Vulkan/D3D12 的 native acquire/present 结果到 typed RHI outcome 映射，并让
   `RhiPresentedSubmission` 原子携带该次非零 swapchain extent，而不是让上层事后查询猜测。
   D3D12 当前用 `FAILED(result)` 的反面统称所有非失败 HRESULT 为 Presented；Vulkan 又把
   present-time `VK_ERROR_OUT_OF_DATE_KHR` 吞成 `Result<void>::Ok()` 后上报 Presented。两者都必须在
   backend-private classifier 修正；Vulkan acquire-time out-of-date 也必须从 fatal Err 改为完成正常无提交
   cleanup 的 unavailable outcome，否则上层强类型仍是假证据。
7. **进程 DPI 必须早于任何窗口。** native Splash 在 CLI 路径可能成为第一个 HWND，而当前 Editor
   executable 没有 DPI manifest。S1 必须由 executable manifest 在进程启动时声明 Per-Monitor V2；
   Splash/SDL 不得晚调 process DPI API，PM/CLI/Splash/Workspace 必须一致。
8. **启动失败回 Project Manager 需要新增 typed outcome。** 当前 coordinator 对
   `RunEditor()` 的错误直接向外返回，不会自动回到 Project Manager；该闭环属于 S1 的必做项。若
   Workspace 已 Show，失败顺序必须是保留 Splash -> 销毁 Workspace/Application -> terminal Fail 关闭
   Splash -> 重建 PM，不能先露出失败窗口。
9. **当前 shader 行为必须准确命名。** 现状是加载预编译 shader package、校验 reflection/variant，
   然后创建 shader module 与首帧所需 pipeline；没有 runtime shader compiler、磁盘 driver cache
   或通用 pipeline prewarm。
10. **原生 Loading 不塞进 `duct_platform`。** `duct_platform` 的既有合同是零渲染逻辑；WIC、
   DirectWrite、Direct2D、独立 COM/Win32 线程属于新的窄目标 `duct_startup_presentation`。普通
   `Window` 只提供 honest deferred-visibility/show/activation 与 surface intent，不能用
   `RevealPreparedFrame` 冒充自己能证明 render present。
11. **产品双 backend 先补真实选择入口。** 当前 Application 未把 backend preference 写入
   `RHIConfig`，SDL window 还无条件声明 Vulkan property。S1-0 可先在 lab 证明两套 backend 的 OS/RHI
   可行性；通过后必须完成 S1-P 的 config -> Application -> Window surface intent -> RHI 闭环，才能做
   D3D12 Editor 产品验收。
12. **进度只按已完成的真实 gate 计算。** 不再给阶段拍脑袋分配 100 个“work units”，也不设
   98% 魔法上限。没有 owner 提供真实 `completed/total` 时，事实进度停在 gate 边界，仅允许视觉
   活动光，不伪造完成度。
13. **未来能力只留兼容位，不伪造阶段。** 项目 Asset Database、插件系统、pipeline cache、全量
    import/cook 扫描尚未成为 Editor 启动基础。S1 不创建空壳 registry、假进度或无 owner 的回调表。
14. **Ready 前不是隐藏运行期。** 为等待 acquire/present/resize 而重试的 pre-ready frame 只处理
    quit/resize/DPI/visibility 等生命周期事件；不投递普通 Editor input/action，不推进 fixed simulation，
    Ready 后也不补跑这段启动时间。
15. **“可以拖出去”不是 ImGui 一个 flag。** 当前任意 `WindowClose` 会设置 global quit，任意 resize
    会进入唯一主 swapchain，RHI v2 也只有隐含 swapchain；直接启用 Viewports 会形成产品级错误。
16. **多窗口的正确形态是一个 Platform、一个 RHIDevice、N 个 Window/PresentationTarget。** 一帧只做
    一次 graphics submission，以 common GPU progress 退休所有主/辅 UI work，再返回 per-target Present
    outcome；不为每个面板创建 device/Application。
17. **S1-C 与 M1-B 共享一次 RHI v3 原子迁移。** 不先做“typed 但仍单 swapchain”的 v3，随后立刻
    推翻成 v4；primary-only startup 是 one-target presentation batch。
18. **Loading 与 SDL 多窗口严格隔离。** 小型 Loading 不是 SDL Window、ImGui viewport 或 RHI target；
    future Editor 只能在 primary Workspace 完成 Ready 后 opt in multi-viewports。
19. **平台支持必须诚实。** Windows Vulkan/D3D12 是 required；X11 实测后 opt in；Wayland 因绝对窗口
    坐标/全局鼠标 contract 不足而 explicit unavailable，不做 silent fallback。
20. **Required viewports 有 creation-time Platform 前提。** 跨原生窗口拖拽依赖
    `PointerRoutingPolicy::CrossWindowDrag`；future redesigned Editor 必须在 Application 创建 Platform 时
    选择它，但仍只在 S1 Ready 后启用 ImGui viewport flags。ImGui backend 不得运行时篡改 SDL global
    hints；当前 Editor 保持 `SingleWindowDefault + Disabled`。
21. **无 submit 也必须有 owner completion。** all-minimized/out-of-date 时 RHI batch 是 Inactive，
    supplemental owner 仍收到含 unavailable/acquire-failure 的 typed frame report；不能只有
    post-submit callback，否则 target recreate 与 UI finalized-frame 生命周期会悬空。
22. **Window 与 target 必须可交叉验证。** RHI target info 记录创建时的 typed `WindowId`；Application
    不只验证两个 handle 各自有效，还验证 primary Window/target 确实绑定同一原生窗口。
23. **retirement fallback 不能是假异步。** per-present completion 可轮询时正常推进 ticket；若只能依赖
    shared present-queue drain，RHI 必须先返回 `DrainRequired`，再由 Application 在明确 safe point 授权。
    drain 成本无法由 M1-0 证明可接受的设备，对 Required multi-viewports 显式 unavailable；禁止把 wait-idle
    藏进 redock/destructor，也禁止让 ticket 永久 pending。
24. **detached OS window 也不能闪空 backbuffer。** secondary viewport 先 hidden create，Show callback 只
    latch 请求；该 target 首次 typed Presented 后才真正 Show。未 Present、创建失败或首帧前 redock 都保持
    hidden 并安全退役。S1-0/M1-0 共同证明 Windows Vulkan/D3D12 的 surface-stable handoff。

因此，本计划经上述修正后可执行。S1 与 M1 分别由两份 executable spec 约束；涉及 RHI v3 的
S1-C/M1-B 以两份规格的交集作为不可拆开的 migration gate。

## 2. 产品链路

```text
Project Manager
  -> typed WorkspaceLaunchRequest
  -> Startup Session + native Splash
  -> handoff revalidation
  -> Application::Create
       -> load config -> explicit backend + Window surface intent + RHIConfig
  -> EditorRenderPath / current workspace model initialization
  -> hidden RenderFrameCompletion::Presented when deferred
  -> show already-presented Workspace
  -> event/resize settle + post-show RenderFrameCompletion::Presented
  -> close Splash and transfer focus
  -> normal Workspace runtime
  -> future redesigned Editor may explicitly enable multi-viewports
       -> ImGui secondary viewport
       -> Platform auxiliary Window
       -> RHI auxiliary PresentationTarget
```

只有 `Ready` 前的失败属于 workspace startup failure，可以携带 gate 上下文回到 Project
Manager。`Ready` 后的运行时错误仍按正常 fatal runtime error 处理，不得把运行时崩溃伪装成
“项目打开失败”。

M1 不改变这条 readiness 边界。即使未来启用多个窗口，Loading 也只等待 primary target；aux
viewport 的创建、失败与 retirement 都属于 Ready 后 runtime，不反向绑架启动事务。

## 3. Track S：Editor Startup Loading

### 3.1 用户可见目标

以本线程提供的工业场景图为视觉 oracle：暗色背景、左下信息层、橙色进度条和右下版本号。
附件的像素尺寸不构成产品 contract；窗口形态参考 UE 的独立小型 Splash。S1 使用 800 × 450
逻辑设计坐标，首选 client size 为 800 × 450 DIP，并按 per-monitor DPI 缩放；任一维不得超过目标
monitor usable work area 的 70%，空间不足时保持 16:9 等比缩小。资产按 800 × 450 / 1600 × 900 /
3200 × 1800 三档提供 clean background，高清资产
只负责高 DPI 清晰度，不改变窗口的逻辑尺寸。最终产品不是播放一张“已经带字的截图”，而是：

- 背景层：无动态文字、无进度条的 clean plate；
- 品牌层：`DUCT ENGINE` 与版本信息；
- 项目层：动作 eyebrow、真实 manifest project name；
- 状态层：真实启动阶段 label/detail；
- 进度层：由冻结的真实 gate 数量和可选 owner-local `completed/total` 计算的单调进度；
- 动效层：省略号、无局部进度时的段内活动光、短时平滑插值。

所有文字和进度都必须由运行时绘制。当前附件只作为方向 oracle；在 clean plate、字体授权与资产
provenance 进入仓库前，不允许把临时目录图片当正式 runtime asset。

### 3.2 四个正交 owner

| Owner | 负责 | 禁止负责 |
|---|---|---|
| `duct_application` startup transaction | gate 目录、状态转换、typed frame completion、prepared/show/visible-present readiness、失败上下文 | 产品文案、窗口绘制、拍脑袋权重、重排真实初始化、插件注册 |
| `duct_platform` Window contract | backend-neutral surface intent、用户不可见创建、show/activate 与 SDL/OS 错误 | 宣称自己证明 present、Loading 绘制、产品文案 |
| `duct_startup_presentation` | 原生窗口线程、DWM/Direct2D 合成、DPI/显示器、消息循环、terminal close/join | Duct 品牌语义、项目加载、engine RHI/DGUI、业务失败策略 |
| `duct_editor_app` startup session | 产品阶段文案映射、视觉模型、生命周期编排、PM 恢复、项目身份交接 | 复制 engine 初始化、吞掉错误、接管 shader/pipeline owner |

### 3.3 启动状态机

```text
Created
  -> Planned
  -> Running(gate 0..N)
  -> Ready(Immediate: typed Presented; Deferred: prepared Present + show + visible Present)

Running -> Failed(gate id + Error) -> PM recovery
Running -> Aborted(OS/Workspace quit before Ready) -> process exit, no PM recovery
```

硬约束：gate ID 唯一；计划在执行前冻结；事件序号递增；进度不得回退；`Ready` 只发送一次；
终态后拒绝新事件。完整 `StartupTransaction` 只由 session/Application 持有；create-time lower owner
只能得到 frozen owner segment 对应的 move-only、非 owning `StartupGateWriter`，没有 terminal/observer
权限，不能进入 runtime object。跨第一帧 readiness observer 使用显式共享所有权，并在
`Ready`/`Failed`/`Aborted` 后从 transaction 解绑。Application
立即释放它的引用；product session 可仅保留无 native resource 的 terminal record 到
`RunEditor()` 返回。普通 snapshot callback 只能投递 mailbox；
独立 terminal callback 才允许同步 close/join presentation。

### 3.4 当前真实阻断项

| 阶段类别 | 当前真实工作 | 政策 |
|---|---|---|
| Handoff | `.ductproj` 解析、canonical path、ProjectId 一致性 | 失败回 PM |
| Config/resources | project snapshot、`engine.toml`、engine root、VFS mount、builtin registration | required 失败回 PM |
| Platform/RHI | backend config、Window surface intent、platform、Workspace window、RHI device、GPU runtime | 失败回 PM；未知 backend 不 fallback |
| Shader/render | 预编译 package 读取与校验、backend variant、module/pipeline/render runtime | 首帧 required 失败回 PM |
| Scene | 打开现存 startup scene；不存在则保持既有“新建未保存 scene”语义 | 损坏/不可读回 PM；不存在记 recovered |
| UI backend/layout | 首帧初始化 font/icon/theme/backend；layout 缺失或数据损坏可诊断恢复 | invariant/执行错误回 PM |
| Present/show | RHI/frame transaction 返回原子携实际 extent 的 typed `Presented`；Windows deferred policy 完成 hidden prepared Present、show、event/resize settle 与 post-show Present | acquire/present out-of-date、occluded 或 framebuffer extent mismatch 继续等待；deferred 链完整后才 `Ready` |

Profiler 当前的可降级 warning 可以记录为 `Recovered`。任何 recovery 都必须有结构化诊断，不能
“静默 fallback”。

### 3.5 Track S 分段

| 批次 | 交付 |
|---|---|
| S1-0 | 小型 native Splash + user-invisible Workspace + prepared Present/show/post-show Present handoff 的 Vulkan/D3D12 可行性证明 |
| S1-P | `rendering.backend`、Window surface intent、Application backend selection 的真实产品前置闭环 |
| S1-A | startup transaction/readiness contract、状态机与纯单元测试 |
| S1-B | expected ProjectId 再校验、typed startup outcome、失败回 PM |
| S1-C | 与 M1-B 原子落 explicit presentation target/batch RHI v3；primary target native outcome -> frame typed completion、Presented extent、正常无提交 cleanup、Application / RenderPath / current workspace model 真实 gate与 visible-window readiness 基础 |
| S1-D | Window Deferred/Show contract、独立 startup-presentation target、executable DPI manifest、Windows 显示线程 |
| S1-E | deferred-show 产品 handoff、editor presentation、clean assets、生命周期接线、自动与手工验收 |

S1 的内部依赖仍保持上述顺序，但母计划会在其间插入 M1 的共享 foundation gates；以 §4.4 为唯一
总执行顺序。S1-0 未证明两个 backend 都能无黑窗交接，不得先铺大面积 public API。任何分段都不能把
mock splash、假阶段、硬编码百分比或 sleep 动画提交到产品路径。

## 4. Track M：Platform Multi-Window + ImGui Viewports Foundation

### 4.1 用户能力边界

M1 交付的是将一个 synthetic dock window 拖出主 dockspace 后形成真实原生 OS window，再拖回并
redock 的底层闭环。它不交付 Inspector、Asset Browser、Scene viewport 或任何 Editor panel。

```text
ImGui docking intent
  -> Duct ImGui PlatformIO adapter
  -> Platform::CreateWindow(hidden) -> typed WindowId
  -> RHIDevice::CreatePresentationTarget
  -> first target Presented -> native Show
  -> one frame / one submission / N target outcomes
  -> redock/close
  -> target retirement
  -> native Window destruction
```

当前 Editor 继续 Disabled；future redesigned Editor 在 S1 Ready 后 opt in。M1-E 用 engine-only lab
作为真实产品能力证据，不能用“API 存在”冒充 detach/redock 已闭合。future product 要 opt in 时，
Platform 必须在创建阶段已选择 `CrossWindowDrag`；这不创建辅助窗口，也不改变 S1 readiness，真正的
viewport flag 仍只在 Ready 后开启。

### 4.2 当前真实阻断项

| 阻断 | 当前事实 | M1 政策 |
|---|---|---|
| Window identity | Event 暴露裸 SDL ID，无 registry/generation | typed runtime-only WindowId |
| close | 任意 WindowClose 设置 global quit | process/primary/aux 三分 |
| resize | 一个 coordinator 驱动唯一 swapchain | primary filter + per-target resize |
| input | 未消费 event 可进入 global Input | aux 只给明确 owner，不广播 |
| RHI | device 隐含一个 surface/swapchain | one device + N presentation targets |
| frame | one BeginFrame/SubmitAndPresent singleton | one presentation batch/common progress/per-target result |
| renderer | one ImGui draw data + one color format | aggregate viewport packet + per-format pipeline |
| lifecycle | close 时 surface/window 顺序未定义 | non-blocking target retirement ticket |
| inactive frame | 只有 submit 后通知，all unavailable 时 owner 无 completion | Inactive/Submitted typed frame report 都 exactly-once |
| identity closure | Window 与 target 只能分别验证 | target info 记录 WindowId，primary/supplemental 交叉校验 |
| platform | Wayland 无可靠绝对坐标 | capability fail closed |

### 4.3 Track M 分段

| 批次 | 交付 |
|---|---|
| M1-0 | Windows Vulkan/D3D12 的 1/2/4 native windows、one-submit、pacing/retirement 可行性证明 |
| M1-A | Platform typed identity、registry、targeted events、display/coordinates/capabilities |
| M1-B | RHI v3 presentation target/batch、Vulkan/D3D12 multi-target、explicit attachments、retirement |
| M1-C | Application primary/supplemental event、frame、minimized/idle 与 shutdown seam |
| M1-D | Duct ImGui PlatformIO/renderer adapter、sticky callback error、IME/DPI、aggregate UI rendering |
| M1-E | engine-only detach/redock lab、backend/platform/perf/soak certification |

细接口、文件、状态机、tests 与 stop gates 以
`docs/plans/batch-m1-platform-multi-window-foundation-spec.md` 为准。

### 4.4 一批任务的唯一总顺序

```text
S1-0
  -> M1-0
  -> S1-P
  -> M1-A
  -> S1-A
  -> S1-B
  -> [S1-C + M1-B: atomic RHI v3 migration]
  -> S1-D
  -> S1-E
  -> M1-C
  -> M1-D
  -> M1-E
```

`[S1-C + M1-B]` 可拆成可 review 的小 commits，但不可形成“typed v3 仍只有 implicit swapchain”
或“multi-target headers 已落地、Application 仍走旧 BeginFrame”的合入状态。S1 的 primary-only path
从第一天就是 one-target batch，避免二次推翻。

该原子边界按 **private scaffolding -> one buildable public cutover -> closure/certification** 执行：cutover
前只允许 backend-private registry/classifier/retirement groundwork，v2 仍是唯一 public product path；cutover
commit 同时迁移 public version/header、两个 backend、dispatch、FrameGraph、mock、Application/S1 consumer
并删除 v2 implicit API；cutover 后只验证/修复 v3，不恢复 shim。原子表示 public contract 只翻转一次，
不表示制造一个无法 review 的全量巨型提交。

## 5. 未来兼容，但不进入 S1/M1

| 能力 | 未来正确接入点 | S1/M1 决策 |
|---|---|---|
| 项目 Asset Database | editor-owned DB 有 schema/version/migration contract 后，打开 required index；全量发现转后台 | 不接工具侧 DB，不扫描全项目 |
| Pipeline cache | RHI/backend 验证 device/driver/schema compatibility 后加载；miss/incompatible 是诊断，不是 fatal | 只为未来 gate id 留命名规则，不实现缓存 |
| Shader prewarm | render pipeline owner 提供真实 required set 后，在首帧前建 required pipelines；其余后台 | 不显示“Compiling shaders” |
| Runtime shader compile | 独立 compiler service、缓存键、诊断与取消 contract 建立后接入 | 当前不存在，不造假 |
| Plugins | manifest/version/dependency/lifecycle/extension registry 落地后，由插件 owner 报告阶段 | 不建立 callback-list 式伪插件系统 |
| Import/cook/thumbnails/VCS | Workspace ready 后进入 Task Center，除非未来 manifest 明确声明启动必需 | 不阻塞 S1 readiness |
| Linux splash | X11/Wayland 各自有真实 backend 后接入同一 startup-presentation contract | S1 显式 capability unavailable + 日志继续 |
| Detached panel persistence | future Editor layout schema + stable product panel ID | 不持久化 Window/SDL/ImGui/RHI runtime handles |
| Mixed-DPI UI visual policy | future UI font/theme owner | M1 只交 truthful per-viewport DPI/extent seam，不重做视觉 |
| Wayland ImGui viewports | upstream/platform 能提供 absolute window/global mouse contract 后重审 | explicit unavailable，不 silent fallback |
| Multi-adapter windows | device-group/resource-sharing architecture | 不为 aux window 私建第二 device |

兼容边界按语义域拆开：S1/M1 共享的 public contract 是同仓静态链接的一次性 source migration，
不保留旧/新双签名；一旦发布，
gate ID 作为日志与诊断身份不得改名或复用，显示文案仍由 editor product catalog 独立演进；in-process
snapshot 不做虚假的 schema version，未来若进入 IPC/持久 telemetry，再新增版本化 DTO adapter。新增
preload owner 只能贡献冻结前的 data-only gate segment，并只拿该 segment 的 `StartupGateWriter`；不能取得
完整 transaction 或向 transaction 注册执行 callback。
这里的“冻结前”只包括 transaction Create 前已知的 product/platform/build capability；启动中才从
manifest/config 发现的工作必须落入预先存在的 owner umbrella gate，不能动态插 gate 或改变本次百分比。

## 6. Track W：从本计划撤出

Workspace v2 的旧 UI 方向不再作为本计划的后续批次。Editor UI 将由后续独立计划推翻重做；当前
不执行、不细化，也不授权修改下列
受保护范围：Project Manager 页面、custom chrome 绘制、DGUI/editor widget/surface/panel 视觉、
Workspace dock 布局与 toolbar。

S1/M1 只在以下窄接口与 Workspace 相交：

1. bootstrap 的 typed launch request/recovery；
2. `EditorRenderPath` 对当前 workspace model 创建期 gate 的报告；当前 Workbench 名称不进入稳定 ID；
3. Application typed first-present + optional deferred-show + visible-present readiness；
4. Workspace 主窗口在 hidden typed `Presented` 后 show，并在 post-show Presented 后 focus handoff；
5. future UI 可在 Ready 后消费 Disabled-by-default 的 supplemental-window/ImGui viewport 接口。

Track W 只有在用户明确重新开启后，才按新 UI 方向另写 batch spec。不得借 S1/M1 顺手制作、修饰或为
当前 Editor UI 建兼容外壳。M1-E 的 synthetic tool windows 只属于 deletable lab，不是 Editor UI。

## 7. 非目标

- Editor Workspace 视觉、面板、toolbar、status bar、command palette 或 dock 改造；
- Project Manager 视觉与真实 workflow 改造；
- 把启动初始化整体异步化或做通用任务调度器；
- runtime shader compiler、持久 pipeline cache、全量 pipeline prewarm；
- 项目 Asset Database、插件系统、import/cook/build/source-control；
- Linux 原生 splash；
- 当前 Editor panel/layout 的 detached persistence 或视觉重做；
- Wayland 上伪装支持 ImGui multi-viewports；
- 每个窗口一个 Application/RHIDevice/render thread；
- 伪造阶段、伪造百分比、为了动画故意延迟启动。

## 8. 宏观完成标准

1. 已有项目从 PM 发起后，Windows 显示真实动态 Loading，而不是黑窗或烘焙文字截图。
2. 进度来自冻结的真实 gate 计划，单调且不在完整 readiness chain 前到达 100%；没有拍脑袋权重。
3. manifest、backend/surface intent、RHI、shader package、render runtime、现存 startup scene、UI backend、
   typed Present、required Show 或 post-show Present 的阻断失败，都带稳定 phase id 回到 Project Manager。
4. acquire-time out-of-date 完成正常无提交 cleanup，present-time out-of-date 完成已提交 retirement；两者
   都不会 Ready。正常路径在 Immediate policy 的匹配 extent Presented，或 deferred policy 的 hidden
   prepared Presented + show + event/resize settle + post-show matching Presented 后，才关闭 Splash 并把焦点
   交给 Workspace。
5. 首帧后的 runtime failure 不回 Project Manager。
6. Windows Splash 首选 800 × 450 DIP、小型居中且可移动；任一维不超过 usable work area 70%，高清
   DPI 不会把它变成准全屏遮罩。
7. Windows UI 线程在任一长阶段中仍能响应移动、重绘和系统关闭；没有主线程 pump 依赖。
8. Linux 不显示假 splash，但仍执行同一启动事务并给出明确 capability diagnostic；S1 不在未验证的
   Linux backend 上强行启用 deferred-show。
9. Vulkan/D3D12 通过同一正式 backend-selection/surface-intent contract 进入 Application，不用 lab
   结果冒充 Editor 产品入口。
10. RHI 对 Vulkan/D3D12 native acquire/present 结果的映射已证明 acquired/Presented 不包含
    out-of-date、occluded/deferred 或未知 success status；Presented 原子携带该次非零 extent，所有
    BeginPresentationBatch 消费者都处理 typed per-target unavailable，不能只检查 outer Result。
11. pre-ready retry 不投递普通 Editor input/action、不推进 simulation，Ready 后不补跑 startup elapsed time。
12. editor executable 在首个 HWND 前声明 Per-Monitor V2，PM/CLI/Splash/Workspace awareness 一致，
    且没有改变受保护 Project Manager 视觉/交互。
13. 没有改动 Track W 的受保护 UI 范围。
14. Platform 有 generation-checked WindowId；process Quit、primary close、aux close 分离，aux
    resize/input 不会作用于 primary swapchain/global Input。
15. 一个 RHIDevice 支持 N 个 explicit presentation targets；每 frame 一个 graphics submission/common
    GPU progress，并返回完整 per-target outcomes；Inactive/Submitted 都向 owner 返回完整 frame fact。
16. Vulkan/D3D12 都通过 1/2/4 window pacing、resize、partial failure 与 retirement；normal aux close
    不做 device-wide wait-idle。
17. ImGui multi-viewports 在 Required lab 中可 detach/redock，callback error、IME、absolute mouse、
    monitor/DPI 与 shutdown 生命周期闭合；Required 只在 creation-time `CrossWindowDrag` Platform 上
    启用；aux 首次可见像素来自已 Presented target，无空窗 flash；Disabled 下当前产品无行为漂移。
18. Windows required；X11 只有实测后 opt in；Wayland explicit unavailable。
19. Loading 从未进入 Platform registry/ImGui/RHI multi-window，并且 primary Ready 前不创建 aux viewport。
20. 完整 `StartupTransaction` 只停留在 startup session/Application owner；下层 owner 只得到冻结且
    互不重叠 segment 的 move-only、非 owning `StartupGateWriter`，不能取得 terminal/observer 权限，
    也不能把 writer 存入任何 runtime UI/渲染对象。
21. RHI v3 按 private scaffolding -> one buildable public cutover -> closure/certification 一次切换；
    不保留 v2 shim 或双 public protocol。S1/M1 探针账本记录机器、驱动、capability 与原始证据，结论只对
    已验证环境成立。
