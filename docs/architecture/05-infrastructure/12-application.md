---
id: application
layer: 12
title: Application
status: v0
path: engine/application/
group: infrastructure
cmake_targets: [duct_application]
depends_on: [core, platform, rendering-rhi, render-core, render-runtime, render-pipeline-forward, scene-renderer, pipeline-cache, gpu-runtime, job-system, resource, ecs, scene, camera]
depends_on_planned: [foundation-lifetime, threading-model, ecs-scheduler]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L12: Application Layer

## 职责

Application 是当前 runtime 的最外层生命周期 owner 和 game loop driver。它负责：

1. 启动流程编排：加载配置，创建 Platform、Window、RHI Device、runtime services、GPU Runtime 和 render path。
2. 游戏循环驱动：轮询事件、更新输入和计时，并把产品渲染帧交给 `product_render_runtime::RenderOneFrame()`。
3. 关闭流程编排：停止新 frame work，等待 GPU 完成，按依赖逆序释放 render path、GPU Runtime、RHI 和基础服务。
4. 生命周期所有权：持有 `Application::Impl` 和 `ApplicationRuntimeState`，并为 render path 构造 borrowed `EngineContext`。
5. 内置 runtime 资源入口：当 render path 声明需要 engine-owned built-in assets 时，从显式配置的 engine resource root 挂载 `/engine`，注册 BRDF LUT、默认 Poly Haven environment、preview sample mesh/texture/material，让 scene/editor paths 通过正常 VFS/AssetRegistry/ResourceRegistry 路径加载，而不是硬编码文件、运行时临时写资产或 fallback。
6. 拥有 Workspace startup transaction 的 Application segment 与跨帧 handoff gate：真实创建 owner 逐项上报 gates，产品 frame 返回 typed primary presentation completion；pre-ready loop 屏蔽普通输入与 simulation，只有 extent 稳定且无 pending resize 的 qualifying Present 才能 one-shot `Ready`。
7. 对显式 opt-in 的 render path 捕获唯一 supplemental presentation owner：按 typed `WindowId` 分流
   非 primary events，把 primary + owner-validated Follower targets 放进同一 presentation batch，并把
   owner-local Inactive/Submitted facts 在 cleanup 后完整回传；Application 不依赖 ImGui/panel 类型。

Application 可以依赖下层 engine modules 并编排它们；下层模块不得 include application 头文件、反向持有 Application 状态，或缓存 `EngineContext` 指针。

### 主世界与 Play 会话

ApplicationRuntimeState 拥有 ApplicationWorlds；后者拥有主 WorldRuntime 和可选独立 Play 会话。
ApplicationWorlds 不依赖原生窗口初始化，headless 测试直接使用真实 owner。每个 WorldRuntime 拥有 ECS/Scene
World、变换、相机、VelocityIntegrator、绑定该世界的 SimulationDomain。ApplicationDesc.simulateMainWorld
显式控制无会话时的主世界模拟：Editor/Project Manager 为 false，runtime-app 为 true。
有会话时 fixed-step 只推进 Play 世界。初始化登记 Scene 默认 codec 及 Camera codec；克隆通过
Scene::CloneTo 保留实体身份、层级、组件与 unknown 记录，并复制存在的 Viewport 输入单例。
渲染缓存单例由新世界系统产生，SimulationStep 由选定 SimulationDomain 发布。

`duct_runtime --project` 在 VFS 挂载和主世界初始化后、内置 render path 创建前，
用 `ApplicationDesc::prepareMainScene` 同步装配项目会话。缺失或损坏的 `default_scene` 是启动错误；
Runtime 用严格 Scene loader，不走编辑器迁移或待保存空场景。无 `--project` 的既有调用不启用装配。
项目 `engine.toml` 的 `[runtime]` 配置如下：

```toml
[runtime]
startup_camera = "b8ac5363-5c64-45b4-8783-f5c4a6cf4df4"
fov_y_degrees = 60
near_plane = 0.1
far_plane = 1000
asset_manifest = "Runtime/LightRoom.ductmanifest"
```

`startup_camera` 是默认场景中已存盘 Transform 实体的 `SceneEntityId`，用其世界姿态；
Runtime 建立内存透视相机，`CameraComponent` 仍不可存盘，宽高比按实际输出。
manifest 路径与普通 payload 条目相对 `content_root`；`.duct/artifacts/` 条目相对项目根，
并沿用 Editor 的注册路径，以保留已发布 Lightmap 的输入身份。Runtime 注册 AssetId，
不扫描、导入或重新 Bake。必需场景 payload 无效时在进入首帧前失败；Surface Lightmap
缺失或过期只告警，场景继续使用实时/探针光照。

EngineContext.applicationControl 的 RequestPlaySession(Start/Stop) 只排队。game_loop 在处理事件/
resize 与 quit 后、当轮模拟和渲染抽取前应用一次请求；渲染回调中的请求在下一轮生效。
重复开始、无会话停止或已有待应用请求返回 InvalidState。边界失败保持原有效会话状态，
保存根错误供 TakePlaySessionError 消费并记录日志，不重试。EngineContext.playWorld 是当前帧
只读 Scene World 借用及可选渲染 WorldId，不能跨帧缓存。

开始会话先完成候选世界克隆和 render path 挂接，再发布；失败候选销毁，编辑世界不变。
Stop 先经 IRenderPath → Instance 解除 WorldId、撤销已发布帧及 pipeline 输入，再销毁 Play 世界；
解除失败保留会话。Application shutdown 同样先释放 render path 的借用，再销毁世界。
Headless 没有渲染路径时只持有世界；不支持世界挂接的 render path 显式返回 Err。
Toolbar、只读门禁与游戏输入捕获由 editor-app 接线，Application 不拥有这些产品状态。
IApplicationControl::ReleaseGameInput 同步调用已有 Input::ReleaseAllForFocusLoss，释放按键、
鼠标按钮和修饰键状态；Stop、失焦和释放快捷键的产品收尾都由编辑器发起。Application 不另存
activeSlot / captureWindow，也不在 Play 会话结束时自动释放输入；主窗口失焦路径保持原样。

RF-00 rendering architecture lock：`duct::app::IRenderPath` 是 application adapter，只负责把
Application game loop、window/viewport 输出、event route、resize、shutdown 和 FrameGraph build
回调接到渲染 runtime。它不是 renderer 内部主抽象；后续产品 scene rendering 的 renderer 主抽象必须是
`IPipeline` / `PipelineInstance`，并由 `RenderSetup` / `FrameLifecycle` 创建和驱动。
Application 不得把 shader/material/pipeline/post-chain/provider 领域决策重新塞回 `IRenderPath`。

## 依赖

### 当前 v0 实际依赖

```text
Application
├── duct_core        -> config/project manifest, Result<T>, log, profiler
│                       time::GameClock / time::FixedStepAccumulator
├── duct_platform    -> Platform, Window, Input, Timer, Event
├── duct_rhi         -> Device / Config / CommandList
├── duct_rhi_dispatch -> config-selected Vulkan / D3D12 device factory
├── duct_render_core -> RF-01 RenderSetup / FrameLifecycle product entry contract
├── duct_frame_graph -> product frame driver graph build/compile/execute
├── duct_gpu_runtime  -> app-owned gpu_runtime::Runtime
├── duct_jobs        -> app-owned JobSystem for renderer CPU parallel work
├── duct_resource    -> VFS, AssetRegistry, resource::Registry
├── duct_ecs         -> app-owned World
├── duct_scene       -> SceneWorld, ComputeWorldTransforms, scene::CameraView
├── duct_camera      -> CameraSystem
├── duct_render_runtime -> RF-05 product scene runtime composition
├── duct_render_pipeline_forward_runtime_provider -> explicit built-in Forward provider registration
└── duct_shader_system -> shader package root loading before render runtime creation
```

### Contract references

- `01-core/foundation-lifetime.md` - owner/borrowed/frame-local/shutdown vocabulary and `EngineContext` borrowing rules.
- `01-core/threading-model.md` - current v0 sequential threading boundary and planned Main/Render/Worker split.
- `01-core/job-system.md` - current `duct_jobs` facade; `ApplicationRuntimeState` owns and explicitly shuts down one `JobSystem`.
- `01-core/ecs-scheduler.md` - current sequential ECS scheduler; worker-backed parallel execution remains planned.
- `01-core/error-policy.md` - initialization, runtime failure, and shutdown error handling policy.

## 模块划分

| 文件 | 命名空间 | 当前职责 |
|---|---|---|
| `engine/application/application.h` | `duct::app` | Public `Application` / `ApplicationDesc` API and move-only owner type. |
| `engine/application/application.cpp` | `duct::app` | `Create()`, move operations, destructor, `Run()`, `RequestQuit()`, scene-only product render path creation. |
| `engine/application/internal/application_internal.h` | `duct::app` | Internal `Application::Impl`, service ownership and `BuildEngineContext()`. |
| `engine/application/application_worlds.h/.cpp` | `duct::app` | ApplicationWorlds owns main/Play state, queued requests, per-world systems and codec assembly, candidate cloning, renderer attachment lifetime, frame-boundary transitions and simulation target selection. |
| `engine/application/rendering_backend_selection.h/.cpp` | `duct::app::detail` | Single config-to-Window/RHI backend selection contract; exposed for pure contract tests and rejects unknown Core enum values before platform startup. |
| `engine/application/startup_transaction.h/.cpp` | `duct::app` | Owner-thread startup state machine, frozen gate plan, owned progress snapshots, observer lifetime/error policy, and move-only weak segment writer capability. It does not execute startup work or own product text/presentation. |
| `engine/application/startup_gates.h/.cpp` | `duct::app` | Stable Application-owned gate IDs and ordered creation/readiness segments. |
| `engine/application/startup_handoff.h/.cpp` | `duct::app` | Pure immediate/deferred primary readiness state machine plus the pre-ready lifecycle-event allow-list. |
| `engine/application/render_frame_completion.h` | `duct::app` | Closed primary-frame result: Presented with exact extent, typed NotPresented reason, or explicit no-render-device. |
| `engine/application/engine_context.h` | `duct::app` | Borrowed service view passed to render paths. |
| `engine/application/engine_resources.h` | `duct::app` | Application-owned `/engine` and shader-package root resolution, VFS mount, and built-in asset registration helpers used by runtime startup and tests. |
| `engine/application/render_path.h` | `duct::app` | App-level render path interface (`Tick`, `BuildFrameGraph`, resize, typed shutdown context) plus `IFrameLifecyclePath` for RF-01 lifecycle-aware adapters. |
| `engine/application/render_path_runtime_contract.*` | `duct::app` | Move-only render-path owner plus a closed lifecycle/physicalization service profile selected at creation time. |
| `engine/application/supplemental_presentation_path.h` | `duct::app` | Optional UI-agnostic owner contract for supplemental Window identity, target collection, and complete Inactive/Submitted frame reports. |
| `engine/application/event_routing.h/.cpp` | `duct::app` | Pure primary/supplemental/process event classification plus fail-closed routing decisions. |
| `engine/application/render_frame_resource_binding.*` | `duct::app` | Shared RF-02 guard that validates a bound RHI frame context matches the active `FrameLifecycle` token, serial, slot, and negotiated frames-in-flight before app/editor paths expose per-frame descriptor slots. |
| `engine/application/app_scene_render_path_adapter.*` | `duct::app` | RF-02 product scene adapter: builds/validates `SetupDesc`, owns `FrameLifecycle`, and delegates current scene drawing to `duct_render_runtime`. |
| `engine/application/internal/render_frame_transaction.h`, `render_frame_transaction.cpp` | `duct::app::product_render_runtime::detail` | Move-only product frame transaction with explicit phases and the single pre-submit cleanup table. |
| `engine/application/product_render_frame_driver.*` | `duct::app::product_render_runtime` | Product facade that validates Application state, collects completed GPU runtime retirements, begins a `RenderFrameTransaction`, and runs it to a terminal state. |
| `engine/application/rhi_frame_retirement_waiter.*` | `duct::app` | Shared RF-02 app-side bridge from `FrameLifecycle` retirement waits to `Device::WaitForFrameCompletion()`, used by product scene/editor/launcher adapters so bound RHI frames are not marked retired before the backend completion boundary. |
| `engine/application/game_loop.h/.cpp` | `duct::app::game_loop` | Current single-thread game loop; injects `platform::Timer` deltas into `duct::time` and drives fixed-step simulation. |

### Planned but not current

These are architecture targets, not current code facts:

- Engine module registry (`Engine.RegisterModule(...)`).
- Runtime topological module initialization.
- Worker-backed ECS scheduler parallel buckets.
- Dedicated Render thread.
- Full headless server/headless render initialization variants.
- Plugin system.

## Public API

### ApplicationDesc

```cpp
using RenderPathFactory =
    std::function<Result<RenderPathRuntimeContract>(RenderPathCreateContext context)>;

struct ApplicationDesc {
    const char* configPath = "config/engine.toml";
    std::optional<std::filesystem::path> projectPath;
    std::optional<core::ProjectId> expectedProjectId;
    std::optional<std::filesystem::path> engineResourceRoot;
    bool enableRendering = true;
    bool renderPathRequiresEngineResources = false;
    platform::WindowChromeMode windowChromeMode =
        platform::WindowChromeMode::NativeDecorated;
    platform::WindowSystemPreference windowSystemPreference =
        platform::WindowSystemPreference::Automatic;
    platform::PointerRoutingPolicy pointerRoutingPolicy =
        platform::PointerRoutingPolicy::SingleWindowDefault;
    platform::WindowSizeConstraints windowSizeConstraints{};
    ApplicationInitialFramePolicy initialFramePolicy =
        ApplicationInitialFramePolicy::Immediate;
    std::shared_ptr<StartupTransaction> startupTransaction;
    std::span<const StartupGateSpec> startupRenderPathGates;

    /// Optional render-path factory injected by the caller.
    /// When null, the built-in config-driven mode is used.
    RenderPathFactory renderPathFactory;
};
```

- `configPath`: Legacy UTF-8 TOML config adapter used only when `projectPath` is empty. Missing files use config defaults. The default render mode is `"scene"`, so rendering-enabled default startup requires a valid `/engine` resource root.
- `projectPath`: Optional owned native `.ductproj` manifest path. When set, `Application::Create()` loads the project, then loads the project-owned native `engine_config` path. Project mode does not silently fall back to default config when the manifest or its engine config is missing.
- `expectedProjectId`: Optional handoff identity for project mode. When present it requires a
  non-empty `projectPath` and a non-null ID; `Application::Create()` compares it with the ID from
  its own manifest load before Platform/Window startup. A mismatch returns `InvalidData` containing
  both identities and never opens a replacement project silently.
- `engineResourceRoot`: Optional owned native physical root for built-in engine resources. When the selected render path requires `/engine`, this takes precedence over the UTF-8 `[resources] engine_resource_dir`; missing, invalid, or non-directory paths return `Err(InvalidPath)` and no alternate path is tried. A configured relative `engine_resource_dir` is resolved against the loaded config file (project mode: the project-owned engine config path); an empty configured value returns `Err(InvalidPath)`. When the selected render path does not require `/engine`, Application does not mount or validate engine resources.
- `enableRendering`: skips RHI/render path creation when false. This is a v0 no-render path, not the final headless contract.
- `renderPathRequiresEngineResources`: requirement declaration for custom `renderPathFactory`. Built-in product mode `"scene"` requires `/engine`. `duct_editor_app` sets this field to true because `EditorRenderPath` embeds the render-runtime forward scene owner.
- `initialFramePolicy`: `Immediate` preserves ordinary runtime/Manager behavior. A Workspace startup transaction may choose `ShowAfterFirstPresentedFrame`; it requires a deferred primary Window and a second stable post-reveal Present before Ready. Application normally owns `Window.Show(NoActivate)` after the qualifying hidden Present. If native visibility is already observed at that boundary, it records that fact instead of retrying `Show`, then still requires a later event-pump generation and visible Present before Ready.
- `pointerRoutingPolicy`: immutable Platform creation policy. Ordinary products stay
  `SingleWindowDefault`; a render path that intends to require cross-window drag must select
  `CrossWindowDrag` before SDL initialization. A backend adapter cannot mutate this global policy later.
- `startupTransaction` / `startupRenderPathGates`: Workspace-only composition inputs. Both are absent for ordinary products. Application claims its own gates and moves only the render-path segment writer through `RenderPathCreateContext`; no complete transaction enters `EngineContext` or render runtime.
- `renderPathFactory`: optional injection point for a custom render path. See **RenderPathFactory contract** below.

### Rendering backend selection contract

`Application::Create()` resolves `config.rendering.backend` exactly once through
`RenderingBackendSelection` before Platform/Window/RHI creation:

| Core config | `WindowDesc::surfaceIntent` | `Config::preferredBackend` |
|---|---|---|
| `RenderingBackend::Vulkan` | `WindowSurfaceIntent::VulkanSurface` | `rhi::Backend::Vulkan` |
| `RenderingBackend::D3D12` | `WindowSurfaceIntent::NativeHandleOnly` | `rhi::Backend::D3D12` |

The two downstream values come from the same selection object; callers must not independently map
them. Unknown enum values return `InvalidData` before platform startup. The RHI dispatch remains the
owner of build/platform availability: a D3D12 request on a disabled or unsupported build returns its
explicit `BackendFailure` and never falls back to Vulkan. After device creation, Application verifies
`Device::GetBackend()` equals the configured selection before continuing. Missing `backend` in an
older config remains Vulkan through the additive Core config default.

### Startup transaction contract

`StartupTransaction::Create()` accepts a non-empty ordered plan of unique `StartupGateId` values and
freezes an owned copy. IDs are parsed once as an ASCII lower-snake dotted namespace with at least two
segments and a 96-byte upper bound. The first snapshot is `Planned` with session-local sequence `1`;
every successful visible mutation publishes a strictly newer owned snapshot. Gate-local progress is
kept as an exact `uint64_t` rational, validates `total > 0 && completed <= total`, and retains the
greatest reported fraction without floating-point accumulation or cross-multiplication overflow.

`CreateGateWriter()` matches a caller-owned ordered span against one exact contiguous range in the
frozen plan. Empty, unknown, non-contiguous, duplicate, and overlapping claims fail explicitly. The
returned `StartupGateWriter` is move-only and holds only a weak control plus an unforgeable
transaction-local segment token. It may begin/update/complete/recover only the next gate in its own
segment and cannot expose `Fail()`, `Abort()`, or `MarkReady()`. A foreign active gate, exhausted
segment, moved-from writer, terminal transaction, destroyed transaction, foreign thread, or observer
reentrancy all fail closed with `InvalidState`.

The transaction alone owns terminal authority. `Fail()` requires an active gate and never advances
completed progress; `Abort()` is valid from pre-terminal Planned/Running states; `MarkReady()` requires
all frozen gates complete and no active gate. Ready/Failed/Aborted are mutually exclusive one-shot
states. Normal progress uses `OnStartupProgress()`; terminal state uses `OnStartupTerminal()` exactly
once and then detaches the observer. A null observer is a valid headless path. The first observer
failure is retained for `TakeObserverFailure()`, the observer is detached, and the real startup state
machine continues unchanged.

`RecoverGate()` completes the active gate while retaining one owned
`StartupRecoveredDiagnostic { gateId, diagnostic }`. Ready, Failed, and Aborted terminalization each
freeze exactly one owned `StartupCompletionReport` before logging every retained recovery with its
stable gate identity and before notifying the observer, so a successful startup cannot silently hide
degraded initialization. The report contains the final progress snapshot, ordered recovered
diagnostics, terminal failure or abort facts as applicable, and remains available through
`GetCompletionReport()` even when the observer is null, detached, or fails. Pre-terminal report access
fails with `InvalidState`; callers receive an owned copy and cannot mutate transaction internals.

`StartupAbortSignal` 是独立于事务终态的线程安全、first-wins 请求通道；允许 native Splash thread 或
owner-thread lifecycle event 请求 `UserQuit` / `OperatingSystemShutdown`。请求本身不调用 observer、不
销毁 presentation，也不把事务自动改成 `Aborted`。后续 writer/segment/Ready 边界返回
`OperationCancelled`，Application 先按 `StartupFailed` disposition 完整回收 render path、GPU Runtime、
presentation target、RHI、JobSystem、Window/Platform，之后 bootstrap coordinator 才以记录的 reason
调用 `Abort()`。`Aborted` terminal callback 在这个清理边界之后关闭并 join Splash；用户取消不会回到
Project Manager，也不会被映射成 workspace startup failure。若取消请求在 owner 已观察并提交 `Ready`
之后到达，则不反转 Ready 终态。

The contract is owner-thread-only and is not a task executor, global service, persisted DTO, product
text catalog, or presentation implementation. Workspace bootstrap now creates the frozen 18-gate plan;
Application claims gates 2-12 and gate 18, while `RenderPathCreateContext` moves the contiguous editor
gates 13-17 into the synchronous factory call. Only Application-private gate 18 capability may cross
frame boundaries. `EngineContext`, render runtime, Workbench and panels never receive the transaction.

### RenderPathFactory Contract

When `renderPathFactory` is set on `ApplicationDesc`, `Application::Create` calls it instead of the built-in mode selection. The result owns both the path and exactly one closed frame-service profile; the frame loop never discovers services with RTTI. The contract is strict — no silent fallbacks:

| Factory return | Application::Create result |
|---|---|
| `Err(code, msg)` | Propagated as init failure — application creation fails visibly |
| `Ok(CreateManagedImported(path))` | Lifecycle-managed product path accepted; a compiled graph requiring transient physicalization is rejected before Execute |
| `Ok(CreateManagedPhysicalized(path))` | Lifecycle + physicalization product path accepted |
| `Ok(CreateLabOrTest(path))` | Accepted only as an explicit isolated lab/test profile; it is not a production fallback |

All three typed constructors reject a null owned path. The two managed constructors also require
the concrete path type to implement their declared service interfaces, so an invalid production
combination cannot be assembled through nullable capability pointers.

When `renderPathFactory` is **not** set (null), the built-in config-driven mode selection is used:

| Config mode | Result | `/engine` requirement |
|---|---|---|
| `"scene"` | `Ok(SceneRenderPathAdapter)` | Yes |
| anything else | `Err(InvalidData, "Unknown render path mode '...'")` — **no silent clear-only fallback** | n/a |

RF-00/RF-02 target boundary：`"clear"`、`"triangle"` 和 `"textured_quad"` are lab/test/sample or
backend smoke paths only, not production `Application` built-ins. Product scene rendering now enters
through `SceneRenderPathAdapter`, which constructs and validates a `SetupDesc`, owns a
`FrameLifecycle`, and uses `app::IRenderPath` only as the application adapter.
The explicit setup overload uses the same validated scene boundary for one swapchain view or
fixed-extent viewport textures sharing the active scene camera. The default product factory
keeps one swapchain view and requires an active environment. The GPU benchmark retains normal
presentation through a small window; its night fixture explicitly allows no environment.
If acquisition resizes the swapchain after scene extraction, the direct swapchain path discards
that frame before building the graph. The existing transaction returns the acquired image and
the next frame extracts at the new extent. Fixed viewport textures do not follow the host extent.
The transaction logs the old and new extents at Debug only after returning the image and
completing cleanup with a healthy device. Cleanup failure and device loss remain errors.
`product_render_runtime::RenderOneFrame()` is the current product RHI frame facade. It creates one
move-only `RenderFrameTransaction`, which begins the declared lifecycle profile, runs render-path
`Tick()` / runtime extraction, obtains the completed rollback token required by transient
physicalization before an RHI batch is active, asks the optional supplemental owner for its current
targets, validates each handle is unique/live/Follower/non-primary and bound to a WindowId owned by
that same owner, then calls `BeginPresentationBatch()` with the explicit primary-first request set.
For physicalized paths, `RenderPathFrameContext::unsubmittedRetirementToken` carries that same
pre-batch proof into graph construction. Resource owners retain it before allocation and use it
only after an unsubmitted batch is aborted; it does not cover any submitted GPU use.
It handles Inactive as a normal no-submit resize/unavailable disposition, binds the Active batch's real
`FrameResourceContext` and complete target facts, acquires render outputs, builds/compiles
the FrameGraph, validates the graph against the closed service profile, physicalizes when declared,
executes, submits/presents once, binds transient records to common GPU progress, exhaustively maps the
primary target outcome to `FrameOutcome`, dispatches one owner-local Inactive or Submitted
supplemental report, and retires the lifecycle frame. Supplemental Presented never advances startup
readiness; only the primary outcome can do so.

`Application::Impl` owns the default GPU frame timer and its single timestamp pool for the device
lifetime. The transaction reads the previous slot after the existing backend fence retirement,
records frame/pass ranges, and resolves before command-list end. `Application::GetGpuFrameTiming()`
returns the latest completed snapshot with an explicit Unavailable/Waiting/Ready status; unsupported
devices keep the ordinary product submission path. The timer is destroyed after the existing
Application GPU-idle shutdown boundary. Timestamp scope and barrier/UI accounting are defined in
[the RHI timestamp contract](../01-core/03a-rendering-rhi.md#gpu-timestamp-合同).

`Application::GetFrameTiming()` and the same query on `IApplicationControl` return an optional
completed CPU record (`frame_timing.h`). The loop samples its native monotonic start before frame
work; the next start completes the unclamped interval. Only a successfully submitted transaction
sets the record's real RHI serial, shared with GPU timing. Inactive/failed frames do not publish a
new record. `waits` holds the offsets/durations of `BeginPresentationBatch` and `SubmitAndPresent`,
including their rebuild/retirement work; wait is their sum and work is interval minus wait. The native
monotonic clock is an asserted platform precondition; reads are noexcept integer values. Application owns only
current/latest CPU records and latest GPU results; product history belongs to the consumer.

`Application::GetCpuScopeTiming()` and `IApplicationControl` expose the latest completed
`CpuScopeFrameTiming` (`cpu_scope_timing.h`): the same real serial and borrowed per-thread scope
spans, valid until the next loop boundary. Application owns the core recorder and injects the
native monotonic clock; job workers are drained before recorder destruction. A boundary seals
finished scopes under the same short lock as scope completion. Cross-frame scopes belong to their
ending frame, with original begin time and thread-local depth retained. Each thread has two
preallocated 1024-record buffers; overflow counts dropped completions without corrupting direct-child
exclusive accounting. CpuScopeFrameTiming carries the captured per-thread scope limit; completed
GpuFrameTiming carries its original slot pass limit (ordinary 64, detailed recording 1024).
Profiler truncation tooltips consume these captured limits, including mixed-limit ranges.
Missing/disabled capture returns nullopt; buffer allocation failure logs the
original error and leaves CPU scope capture unavailable while ordinary rendering continues.
`SetCpuScopeRecordingEnabled` takes effect at the next boundary. The editor requests it for the
Profiler page or Stats Overlay; history and frozen snapshots remain in the editor model.

GPU passes preserve their full registration name and carry `startNs` relative to the frame's first
GPU timestamp plus explicit Scene/Editor ownership. Optional `gpuStartCpuNs` maps that first tick
using a native calibration sampled before recording and retained with the frame slot. CPU starts
use the same QPC/CLOCK_MONOTONIC domain. Unsupported calibration leaves this mapping absent while
relative pass timing remains usable; other calibration/readback failures retain `Err`.
`IApplicationControl::GetGpuFrameTiming()` exposes the same completed snapshot. CSV schema, pass
duration math, query capacity and benchmark inputs are unchanged. `DUCT_GPU_TIMING_CSV` only writes the existing CSV capture.

Pass registration also owns `displayName` metadata in `Builder::PassOptions`. Omitted metadata
resolves to the original name at registration; authored labels may receive a scoped view prefix.
`ViewRequest.displayNamePrefix` passes through the existing runtime/Forward view settings without
inferring purpose from output IDs or ownership. Frame-graph timing metadata, retired timer slots
and `GpuPassTiming` own the resulting strings. Editor history and frozen snapshots copy them;
display labels do not replace registration identities, RHI markers or CSV names.

FrameGraph resolves Owner at registration: an explicit pass Owner overrides a nested RAII default
scope, whose outer default is Scene. `ViewRequest.owner` is copied through runtime view settings;
Forward's existing per-view build loop applies the scope around retention/assembly without inferring
ownership. Editor-only passes explicitly declare Editor, and thumbnail preview requests carry Editor.

The transaction phase is the cleanup source of truth. Its single exhaustive phase table decides
RHI abort, physicalized-resource abort, and early versus prepared lifecycle abort. The original
operation error remains the root; cleanup failures are retained as related errors in execution
order. Submitted outcomes never enter never-submitted cleanup, and untrackable GPU work enters
terminal device-lost ownership without a fabricated retirement token.

### Supplemental presentation and event routing

`RenderPathRuntimeContract` captures `ISupplementalPresentationPath*` only when the concrete owned path
implements that interface; there is no runtime registration table, RTTI discovery or second owner.
The interface exposes exactly four capabilities: `OwnsSupplementalWindow(WindowId)`, collect current
targets, consume one complete call-scoped frame result, and service runtime retirement at the formal
Application safe point. Returned vectors are Application-owned; references do not escape the callback.

Event order is process `Quit`, primary close/resize/input, then supplemental ownership. A valid
non-primary WindowId must be claimed by the captured owner or the frame fails closed; it is never
broadcast to global `Input`. Supplemental close/resize/focus enters only the owning render path;
aux close cannot set process quit, and the primary resize coordinator ignores it. Primary unconsumed
input retains the existing global Input path. Primary focus loss explicitly releases global down state;
aux key-up is not used as a hidden repair mechanism. After ownership admission, a render path may
explicitly return InputOnly for supplemental KeyDown/KeyUp, MouseButtonDown/MouseButtonUp,
MouseMove or MouseWheel. Only those input events enter gameplay Input; Focus, Close, Resize and
TextInput remain isolated and do not trigger primary focus-loss release. Supplemental mouse local
coordinates belong to their own window: relative gameplay uses delta, not absolute positions.

For every frame, Application returns complete owner-local facts even when no target is acquired.
`SupplementalFrameInactive` contains unavailable and failed-acquire facts without a fake
GPU progress value. `SupplementalFrameSubmitted` contains the one common submission
progress plus unavailable/failed-acquire facts and exactly one outcome for each acquired owner target.
Target-local failure is data for the supplemental owner, not an automatic primary failure. Callback
failure itself is an invariant/cleanup failure and propagates only after the transaction has completed
the required no-submit cleanup or post-submit tracking.

Each safe frame boundary services presentation retirement in `PollOnly` mode.
`RunFrame()` first polls Application-owned `gpu_runtime::Runtime::CollectRetired()` before beginning
its transaction, provided the device has not been lost. This services completed runtime records even
when the frame subsequently fails or has no eligible presentation target. Pending GPU work remains
retiring; this poll introduces no device-wide wait. Device loss keeps its explicit shutdown policy.
After a successful terminal completion has ended command recording, consumed or aborted its
presentation batch, and retired or aborted its lifecycle frame, `RunFrame()` invokes the
supplemental owner's formal retirement safe-point capability exactly once.
A backend-declared shared present-queue drain is allowed only there; no Window destructor,
aux callback, or render-path `Tick()` performs a hidden device-wide wait. Safe-point failure is returned
as the product frame failure. If the primary is minimized but an eligible aux target exists, the batch
still runs. When no target is eligible, the loop uses bounded `WaitForEvents` pacing instead of
busy-spinning, then returns through the one normal poll/route path.

This orchestration deliberately remains in `duct_application` because the real product entry is
single-threaded and still borrows mutable `EngineContext`, window/output, and Application-owned RHI
state. It may move below this boundary only after an immutable render-domain frame snapshot, an
explicit RHI submit/present owner and thread handoff, device-loss/shutdown ownership, and equivalent
transaction evidence exist. `PipelineInstance` existing by itself does not satisfy those
gates; pipelines already own their transient pools and ledger state without owning the outer
Application/RHI frame. See ADR 0002.

Lifecycle token serial and RHI frame serial are distinct domains even in the current single-threaded
transaction. The lifecycle serial counts product-frame attempts; the RHI serial counts only Active
presentation batches, because an Inactive batch owns no command frame. Resource binding therefore
requires a valid RHI serial plus exact frames-in-flight/slot alignment, but never serial equality.
The lifecycle resource-slot cursor advances only after `AcquireOutputs`, and
`RhiFrameRetirementWaiter` maps the lifecycle serial to the submitted RHI context.

RF-03/RHI v3 make the injected frame identity mandatory for current-frame presentation-target imports. Render paths
must declare imported presentation/viewport/offscreen resources with ownership, target identity, extent, output
kind/policy, and frame serial/slot where relevant before a pass can access them. The application
adapter may bind real RHI frame resources after an Active batch is established, but it must not grow into a renderer
abstraction or expose long-lived owner state to pass callbacks.

`RenderPathCreateContext::rendering` carries the resolved startup `RenderingConfig` by value.
The built-in scene path consumes its temporal AA settings. The Editor also uses the snapshot to
initialize project Settings, comparing restart-only preferences with the actual presentation mode
and device backend. Project edits remain owned by the Editor render path; this handoff adds no
mutable settings service to `EngineContext`.

The built-in factory is also accessible for testing via `engine/application/create_render_path.h` (`CreateRenderPath(std::string_view, RenderPathCreateContext)`).

RF-11.2 transient physicalization uses `IFramePhysicalizationPath` as a neutral adapter seam
declared by `RenderPathRuntimeContract`, never discovered by `dynamic_cast`.
`SceneRenderPathAdapter` only delegates to `Instance`; it does not own
`TransientResourcePool` or GPU Runtime transient ledger state. Successful submit uses the real
submitted GPU progress token. `Physicalize()` receives an already-completed rollback token obtained
before `BeginPresentationBatch()`; later never-submitted aborts also require explicit completed tokens
and must not invent empty retirement tokens. The explicit `SubmitPresentationBatchOutcome`, never a
before/after progress comparison, decides whether the frame was submitted. Outer `Err` is the only
never-submitted result and uses the prepared-stage cleanup path. Every tracked
`SubmittedPresentationBatch` binds physicalized resources to its valid common GPU progress token;
untrackable submission enters terminal
device-lost ownership without manufacturing a token. Never-submitted lifecycle aborts are marked
retired through `FrameLifecycle`, while submitted frames become reusable only after the
lifecycle observes GPU completion.

The scene and editor adapters confirm GPU submission without ending the scene frame. After
`SubmitPhysicalizedFrame` records the tracked batch token, their `RetireFrame` calls
`Instance::EndFrame(serial, true)` before retiring the lifecycle frame. Forward can therefore retire
replaced or omitted view resources with their actual last submission token, including during resize.
If scene closure fails, the adapters still perform lifecycle retirement and RHI completion tracking,
preserving cleanup failures as related errors.

`render_runtime::Instance::Create` is the RF-05 product scene rendering entry. Runtime
`"scene"` no longer creates or owns renderer technique details directly; `SceneRenderPathAdapter`
loads the configured shader package root into `shader::Library`, creates a runtime pipeline registry,
registers the built-in Forward provider, selects `render_pipeline_forward::kRenderPipelineId`, and creates the
render-runtime owner after RenderSetup validation. Forward PBR / sky / IBL / tonemap composition
then runs behind the render-runtime neutral pipeline instance/control path. Runtime `"scene"` uses the default `EcsWorldCamera` source,
`bootstrapSampleScene=false`, and product `RequireActiveEnvironment` policy. Because `"scene"` declares `/engine` as required,
Application mounts the configured engine resource root at `/engine` and registers the built-in BRDF
LUT, `kiara_1_dawn.ductenv` default environment, and checked-in preview mesh/texture/material before
creating render paths. Built-in resource registration makes assets addressable; it does not create
sample scene entities or a default `EnvironmentComponent`. When a scene/editor
world explicitly provides an active `EnvironmentComponent`, the forward runtime resolves
the referenced environment and BRDF LUT through the normal VFS/AssetRegistry/ResourceRegistry path.
Missing required `/engine` resources make creation or frame update fail explicitly.
Real-content IBL validation lives in the DamagedHelmet GPU E2E path.
Editor preview declares the same requirement through `ApplicationDesc::renderPathRequiresEngineResources`
and uses `ExternalSceneCameraView` plus
`bootstrapSampleScene=false`. External camera mode is an explicit per-frame input contract: callers must
submit `scene::CameraView` via `SetExternalCameraView` before extraction; if they do not, extraction returns
`Err` instead of writing an inactive camera view or letting `RenderCameraSystem` synthesize an identity fallback.

### IRenderPath and EventDisposition

```cpp
enum class EventDisposition : std::uint8_t {
    PassThrough = 0,
    Consumed = 1,
    InputOnly = 2,
};

enum class RenderPathShutdownDisposition : std::uint8_t {
    NormalExit,
    StartupFailed,
    RuntimeFailure,
};

struct RenderPathShutdownContext {
    EngineContext& engine;
    RenderPathShutdownDisposition disposition;
};

class IRenderPath {
  public:
    // ... existing interface ...

    /// Route a platform event BEFORE it reaches Input::ApplyEvent.
    /// Return Consumed to prevent the event entering the global Input system.
    /// Return PassThrough (or Err) to let normal processing continue.
    /// InputOnly updates gameplay Input but suppresses default actions such as Escape shutdown.
    ///
    /// System events (Quit, WindowClose, WindowFramebufferResize) are NEVER
    /// passed to HandleEvent — the game loop bypasses Consumed for those.
    ///
    /// Default implementation returns PassThrough.
    virtual auto HandleEvent(EngineContext& engine,
                             const platform::Event& event) -> Result<EventDisposition>;
};
```

HandleEvent error handling: errors are logged as WARN and treated as PassThrough — the event is never silently dropped.

### Application

```cpp
class Application {
public:
    static auto Create(const ApplicationDesc& desc) -> Result<Application>;

    Application(Application&& other) noexcept;
    auto operator=(Application&& other) noexcept -> Application&;
    Application(const Application&) = delete;
    auto operator=(const Application&) -> Application& = delete;

    ~Application();

    auto Run() -> Result<void>;
    void RequestQuit();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    explicit Application(std::unique_ptr<Impl> impl);

    friend auto game_loop::Run(Application& app) -> Result<void>;
    friend auto product_render_runtime::RenderOneFrame(Application& app)
        -> Result<FrameOutcome>;
};
```

Key points:

- `Create()` is a static factory because initialization can fail.
- `Application` is move-only because it owns platform, window, RHI and runtime services.
- `Run()` delegates to `game_loop::Run()` after checking `impl_`.
- `RequestQuit()` is an async quit request applied by the current frame loop.

## Current Runtime Ownership

### `Application::Impl`

```cpp
struct Application::Impl {
    config::EngineConfig config_;
    std::optional<config::Project> project_;
    platform::Platform platform_;
    platform::Window window_;
    platform::Input input_;
    platform::Timer timer_;
    std::unique_ptr<rhi::Device> rhiDevice_;
    rhi::PresentationTargetHandle primaryPresentationTarget_{};
    std::unique_ptr<ApplicationRuntimeState> runtimeState_;
    std::optional<RenderPathRuntimeContract> renderPathRuntime_;
    std::shared_ptr<StartupTransaction> startupTransaction_;
    std::optional<StartupGateWriter> startupHandoffWriter_;
    std::optional<StartupHandoffStateMachine> startupHandoff_;
    bool shouldQuit_ = false;
};
```

### `ApplicationRuntimeState`

```cpp
struct ApplicationRuntimeState {
    jobs::JobSystem jobSystem;

    io::VFS vfs;
    resource::AssetRegistry assetRegistry;
    std::unique_ptr<resource::Registry> resourceRegistry;

    ecs::World world;
    std::unique_ptr<scene::World> sceneWorld;
    std::unique_ptr<scene::ComputeWorldTransforms> computeWorldTransforms;
    std::unique_ptr<camera::CameraSystem> cameraSystem;
    std::unique_ptr<scene::VelocityIntegrator> velocityIntegrator;
    std::unique_ptr<ecs::SimulationDomain> simulationDomain;

    std::unique_ptr<gpu_runtime::Runtime> gpuRuntime;
};
```

### `EngineContext`

`BuildEngineContext()` returns a borrowed view over `Impl` and `ApplicationRuntimeState` services. It does not transfer or extend ownership.

Rules:

- Render paths may use context only during the callback that received it.
- Render paths must not persist `EngineContext*` or raw service pointers from it.
- `EngineContext::project` is non-null only in project mode. Callers that require project-owned content must fail explicitly when it is null.
- `EngineContext::memorySampler` is the Application-owned opt-in memory sampler and may be null. Owners submit value copies on their legal thread and must not cache the pointer or an observed object. The enabled sampler owns one writer thread and a 600-sample bounded queue. `Submit` stamps and enqueues without file operations or waiting; overflow drops the new sample. Destruction drains and joins before writing summary accounting. Two 8 MiB segments and optional/unavailable readings remain the output contract; see [memory checks](../../engineering/memory-checks.md).
- Cached runtime handles are allowed only when their owner registry lifetime and invalidation rule are documented.
- Missing required services must fail explicitly; no silent fallback to half-initialized rendering state.

## 当前 v0 初始化流程

```text
Application::Create(desc)
  0. Validate startup composition and claim Application-owned gate segment when present
     - deferred policy requires rendering + startup transaction
     - startup render-path gate segment requires a custom factory and the same transaction
  1. If desc.projectPath is set, LoadProject(desc.projectPath)
     - missing/malformed project manifest -> Err
     - missing project-owned engine config -> Err
     - desc.expectedProjectId mismatch -> InvalidData before Platform startup
     - expectedProjectId without projectPath, or Null expectedProjectId -> InvalidData
  2. Load EngineConfig
     - project mode uses Project.engineConfigPath
     - no-project mode uses desc.configPath
     - missing no-project config file -> defaults
     - malformed config file -> Err
  3. Resolve rendering backend once into Window surface intent + RHI preferred backend
     - unknown value -> Err before Platform startup
     - disabled/unsupported backend -> explicit RHI dispatch Err; no fallback
  4. Resolve built-in/custom render path engine-resource requirement
     - scene -> required
     - external factory -> ApplicationDesc::renderPathRequiresEngineResources
  5. Within the app.resolve_engine_resources gate (steps 3-5), resolve resource roots before
     Platform/Window/RHI startup:
     - if required, resolve and validate engine resource root
       - ApplicationDesc::engineResourceRoot overrides config
       - configured [resources] engine_resource_dir is resolved relative to the loaded config file
       - configured missing/non-directory root -> Err
     - resolve shader package root from [rendering] shader_dir
       - empty (default) -> compile-time DUCT_SHADER_DIR root, no package manifest check
       - explicit -> resolved relative to the loaded config file and required to contain
         shader_packages.ductshader; a missing manifest fails here with Err(InvalidPath) naming
         the resolved path plus the migration hint, before any render path loads the package
     - migration: an explicit shader_dir resolves config-file-relative instead of to the
       compile-time root (the former "shaders" literal special case is gone); removing the key
       falls back to the engine default shader root
  6. Init profiler
     - failure logs WARN and continues
  7. Create Platform
  8. Create Window with selected surface intent and initial visibility policy
  9. Create the selected RHI Device when rendering is enabled; verify actual backend and the
     factory-returned primary target's WindowId identity
 10. Create ApplicationRuntimeState
 11. Initialize runtime VFS mounts
     - VFS
     - if required, mount configured engine resources at /engine and register built-in assets
     - project mode mounts Project.contentRoot at /project
 12. Initialize JobSystem
 13. Create runtime services
     - VFS
     - AssetRegistry
     - resource::Registry
     - World
     - SceneWorld
     - ComputeWorldTransforms
     - CameraSystem
 14. Create SimulationDomain, register built-in fixed-step simulation systems, and build it
 15. Create gpu_runtime::Runtime when RHI exists
 16. Build temporary EngineContext, move the render-path gate writer through
     RenderPathCreateContext, create configured render path, and require that segment exhausted
 17. Claim/begin the single cross-frame workspace.complete_startup_handoff gate when present
 18. Assemble Application::Impl and return Ok
```

Initialization failures return `Result<Application>::Err` and rely on RAII to clean already-created values.

## 当前 v0 关闭流程

```text
Application::~Application()
  1. If moved-from, return.
  2. Stop accepting new frame work by leaving Run()/destructor path.
  3. If RHI exists:
     - `Device::WaitIdle()`
     - build borrowed EngineContext
     - `renderPath->Shutdown(RenderPathShutdownContext{context, disposition})`
     - reset renderPath
     - reset gpu_runtime::Runtime
     - release primary presentation target
     - service its retirement at the explicit no-active-batch queue-drain safe point and verify ticket
     - reset Device
  4. `JobSystem::Shutdown()` unconditionally, after render path / culling systems are gone.
  5. Let remaining runtime state, Window, Platform, and config values destruct by ownership.
  6. Shutdown profiler.
```

Application owns one `RenderPathShutdownDisposition`: a successful post-ready `Run()` records
`NormalExit`; an error while gate 18 is still active, or a user/OS abort before Ready, records
`StartupFailed`; post-ready failure records `RuntimeFailure`. Render paths may map the disposition into
local cleanup/commit policy, but may not inspect `StartupTransaction` or infer readiness themselves.

This v0 path intentionally uses `WaitIdle()` during shutdown before releasing render path and GPU Runtime resources. Long-term GPU retirement should move to fence/timeline-managed release queues as described by `foundation-lifetime.md`; `WaitIdle()` should remain a shutdown/resize/simplification tool, not normal per-frame resource retirement.

## 当前 v0 Game Loop

Current `game_loop::Run()` is single-threaded and uses a **fixed-timestep
simulation / variable-rate render** structure (accumulator pattern). The fixed
step is provided by `duct::time::FixedStepAccumulator` in Core; Application
owns the loop instance and feeds it scaled game deltas from `duct::time::GameClock`.
dt-consuming systems (physics, gameplay) plug into this seam; rendering stays
variable-rate. Tick rate is configured via `[simulation] tick_rate` in
`engine.toml` (default 60 Hz, valid range 1..1000 Hz) — this is also the value networking's
authoritative server tick will consume (see `26-networking.md`).

> **Known gap (intentional):** render interpolation between the previous and
> current simulation state is **not** implemented yet. `FixedStepAccumulator`
> exposes `InterpolationAlpha()`, but the current loop does not publish it.
> `SimulationDomain::Step()` owns fixed dt/tick only. Both product render paths currently
> create their frame snapshot with alpha `0.0`; interpolation needs a real render consumer.

Current `game_loop::Run()` is single-threaded:

```text
while (!shouldQuit) {
  startupPending = startupHandoff.has_value()
  PollEvents()
  if !startupPending:
    Input.BeginFrame()

  for each event:
    resizeCoordinator.Observe(event)

    if startupPending:
      if Quit or WindowClose:
        StartupTransaction.RequestUserQuit/RequestOperatingSystemShutdown()
        return OperationCancelled
      else if IsStartupLifecycleEvent(event.type):
        RouteEventDecision(event, renderPath, context)
      // ordinary key/mouse/text/action events are intentionally discarded
      continue

    isSystemEvent = (Quit | WindowClose | WindowFramebufferResize |
                     WindowInteractiveResizeBegin | WindowInteractiveResizeEnd)

    if not isSystemEvent and renderPath exists:
      result = renderPath.HandleEvent(context, event)
      if result.IsErr()  → log WARN, treat as PassThrough (no silent drop)
      if result == Consumed → skip Input.ApplyEvent for this event

    if not system and not consumed:
      Input.ApplyEvent(event)

    if Quit or WindowClose → shouldQuit = true
    if not consumed and result != InputOnly and KeyDown(Escape) → shouldQuit = true

    // Keep only the newest framebuffer extent. During interactive resize rebuild at most
    // every 33 ms; WindowInteractiveResizeEnd forces the final extent immediately.
    // A primary WindowRestored without a later non-zero framebuffer-resize event keeps a
    // reconciliation request alive until the live framebuffer can be queried at non-zero size.
    if resizeCoordinator.NeedsFramebufferExtentReconciliation() and liveFramebuffer > 0 →
      RHI.NotifyPresentationTargetExtentChanged(primaryTarget, liveFramebuffer) +
      renderPath.OnFramebufferResized
      resizeCoordinator.ConfirmFramebufferExtentReconciled()
    if resizeCoordinator.TakeReadyExtent() →
      RHI.NotifyPresentationTargetExtentChanged(primaryTarget, extent) +
      renderPath.OnFramebufferResized

  if startupPending:
    reconcile live framebuffer size with primary target before render
    // do not advance Timer/GameClock/fixed simulation
  else:
    rawFrameDelta = Timer.Tick()        // physical steady-clock delta
    frameDelta = GameClock.Advance(rawFrameDelta)

  runtimeState.ApplyPlaySessionRequest(renderPath) // before simulation/extract; errors remain observable

  // ── Fixed-timestep simulation ──
  // Decouples simulation rate from the variable render rate (accumulator
  // pattern). Steps run at config.simulation.tickRate (default 60 Hz),
  // capped at kMaxStepsPerFrame=5 to bound the spiral of death.
  simSteps = startupPending ? 0 :
             (interactiveResize ? 0 : simAccumulator.Advance(frameDelta.scaledSeconds))
  for step in [0 .. simSteps):
    runtimeState.StepSimulation(fixedDt, simTick++) // Play, else explicitly enabled main world

  // Pre-render transform propagation is currently forward runtime owned:
  // Instance drives the forward pipeline extraction after transforms
  // before render extraction so render systems read up-to-date LocalToWorld.
  // Each view chooses its attached world and ECS or external camera independently.

  completion = product_render_runtime::RenderOneFrame(app)

  if startupPending:
    action = startupHandoff.ObserveFrame(
      completion, liveFramebuffer, resizePending, windowVisible, eventPumpGeneration)
    Continue              -> WaitForEvents(16 ms)
    ShowWithoutActivation -> Window.Show(NoActivate), require a later event-pump generation
    NativeRevealObserved  -> record native visibility, require a later event-pump generation
                              and visible Present; never retry Window.Show
    MarkReady             -> complete gate 18, MarkReady(), release transaction/writer,
                             reset Timer/GameClock/fixed-step accumulator
  else if completion is FrameNotPresented and not supplementalPresented:
    // Sleep only when the frame presented nothing at all; a visible supplemental target keeps
    // pacing from its own present instead of waiting on the hidden primary.
    WaitForEvents(16 ms)

  DUCT_PROFILE_FRAME()
}
```

`WindowMinimized` publishes a zero primary extent through `WindowResizeCoalescer`, even when the
native framebuffer keeps its previous dimensions. Resize and DPI notifications cannot reactivate
that target until restore; supplemental targets continue using their own availability. The zero
extent only updates RHI availability; render-path resize callbacks retain their non-zero size contract.

`WindowRestored` is an availability boundary, not proof that the operating system will also emit a
new framebuffer-resize event. If the restored normal size equals the pre-minimize size, Windows may
emit only the restore lifecycle fact. Application therefore reconciles the primary target from the
live framebuffer after the event pump and keeps retrying while that query is still zero. This clears
backend-local deferred `ZeroExtent` state without requiring a maximize/resize gesture. Supplemental
restore events never mutate the primary presentation target.

### Event Routing Rules

- While startup gate 18 is active, only quit/close/resize/DPI/move/focus/minimize/restore lifecycle
  events reach the narrow route; ordinary input, text, pointer and product action handling are suppressed.
- A pre-ready quit first records a thread-safe cancellation request and returns
  `OperationCancelled`. Application teardown releases retained startup/render/platform resources;
  only then does the bootstrap coordinator terminalize the transaction as `Aborted` and exit without
  returning the user to Project Manager as a startup failure.
- `HandleEvent` is called **before** `Input.ApplyEvent` for all non-system events.
- Close/framebuffer system events bypass `HandleEvent`; interactive-resize begin/end also notify the render path but cannot be consumed.
- System events never enter the ordinary `Input` state.
- A `Consumed` result prevents the event from entering the `Input` system and from triggering the `Escape` quit shortcut.
- `InputOnly` enters gameplay Input and suppresses Escape quit; it cannot consume system events.
- `Consumed` cannot suppress close, framebuffer resize, or interactive-resize lifecycle events.
- `HandleEvent` errors are non-fatal: they log at WARN level and fall through to PassThrough.

### Current loop status

| Capability | Current v0 | Planned owner |
|---|---|---|
| Platform events/input | Implemented, Main-owned. | Application remains owner. |
| Render path tick/build | Implemented, Main-owned. | Future render thread may own execution once contract exists. |
| FrameGraph compile/execute | Implemented in loop for current render paths. | Future render domain. |
| Startup readiness | Implemented for the primary target through typed frame completion, stable extent/pending-resize checks, pre-ready input/simulation suppression, and immediate/deferred handoff policies. Formal GPU integration verifies the ordinary hidden path and injected native-reveal path both reject a reveal-adjacent stale-extent Present and reach `Ready` only after a later stable visible target Present. | Application remains the readiness owner; editor-app separately owns native startup presentation and visual assets. |
| ECS systems | Fixed-step simulation runs through `SimulationDomain`; render-side transform flush runs once per frame before render. | Worker-backed scheduler execution and broader staged app integration remain future. |
| Job workers | `ApplicationRuntimeState` owns one initialized `JobSystem`; scene preview culling uses `ParallelFor`. | Broader ECS/resource consumers remain future. |
| Dedicated Render thread | Not present. | `threading-model.md` target. |
| Async resource callbacks | Not integrated as a frame stage. | Resource + JobSystem contracts. |
| Physics fixed timestep | Not integrated. | Physics module + scheduler stages. |

## Planned Loop Direction

The target architecture remains a staged engine loop, but full loop parallelism is gated on ECS Scheduler and render-thread ownership:

```text
Main:
  PollEvents
  BeginFrame
  ECS Scheduler stages
  PreRender sync point
  EndFrame cleanup/resource callbacks

Render:
  consume PreRender snapshot
  build/execute frame graph
  submit/present

Job Workers:
  execute ECS buckets and background CPU jobs through JobSystem counters
```

Until those contracts exist, documentation must mark parallel ECS execution, worker-backed
resource loading, and independent render-thread ownership as planned. The current `JobSystem`
is available as an Application-owned service, but only opt-in renderer culling consumes it.

## Error Handling

### `Create()`

- Project manifest/config parse, Platform, Window, JobSystem, RHI, GPU Runtime, and render path creation failures return `Err`.
- Configured backend selection is fail-closed. Disabled/unsupported D3D12 errors propagate from
  `duct_rhi_dispatch`; Application never retries Vulkan.
- `StartupTransaction` invariant mutations fail explicitly and never degrade to warnings. Observer
  failures are captured/detached without changing the underlying startup result.
- Profiler initialization failure is non-fatal and logs `WARN`.
- No initialization step should silently substitute a half-initialized service.

### `Run()`

- Calling `Run()` on a moved-from Application returns `Err`.
- Current frame rendering errors are logged and usually abort only the current frame:
  - `RenderFrameTransaction` terminalizes every recoverable pre-submit failure through one
    phase-to-cleanup table. A `Tick()` or pre-RHI token failure aborts only the lifecycle; active-RHI
    phases also abort RHI; physicalized phases also roll back transient ownership; prepared phases
    use the prepared/no-GPU-work lifecycle cleanup.
  - The operation error remains the root and any physicalized-resource or lifecycle abort failure
    is appended as a related error in cleanup execution order; cleanup errors are never reduced to
    warning-only messages.
  - FrameGraph compile also rejects undeclared access, missing imported ownership/extent, invalid
    output policy, and stale represented output serial/extent instead of falling back to raw RHI state.
  - A successful `Tick` or `BuildFrameGraph` may report a frame-local failure through
    `TakeRecoverableFrameFailure`. The driver consumes it before further graph work/submission,
    aborts all acquired ownership, and continues only if cleanup succeeds. A normal `Result` error,
    device loss, or failed cleanup still terminates the run; partially built graphs are not submitted.
  - Command list begin/end failure aborts the frame.
  - Product submission prepares the render lifecycle before `SubmitAndPresent()`. The RHI result is
    the single source of truth for submission: outer `Err` means the command list definitely did not
    reach the GPU; every `Ok(SubmitPresentationBatchOutcome)` means native submission occurred.
    `SubmittedPresentationBatch` carries valid common GPU progress plus exactly one fact per acquired
    target. Primary Presented becomes `FramePresented{exactExtent}`; typed unavailable/out-of-date/
    occluded/surface-lost/still-drawing becomes `FrameNotPresented`; target failure is returned only
    after submitted lifecycle/resource retirement tracking is closed. An untrackable submission carries no fabricated progress,
    confirms the submitted fact, and enters terminal device-lost ownership without canceling,
    issuing a retirement token, or releasing resources as never-submitted. Preparation alone never
    commits submitted render-runtime resource state. Prepared-frame cleanup attempts UI/runtime
    closure and lifecycle retirement in execution order. Cancellation occurs only after every
    subordinate cleanup stage and retirement succeed; otherwise the first error remains the root,
    later cleanup errors are related, and lifecycle ownership enters terminal/device-lost safety
    without releasing the slot for reuse.

`System::OnUpdate()` remains nullary, so systems with fallible side effects surface deferred
errors through `System::LastError()`. `SimulationDomain::Step()` aggregates the first scheduler
or system error for the fixed-step domain.

## Headless Status

`ApplicationDesc::enableRendering = false` currently skips RHI/render path creation. It still creates core runtime services, including the app-owned `JobSystem`. It does not yet implement full headless server, headless render, CLI asset cook, networking, or offscreen render initialization.

Planned headless modes must define:

- Whether Platform owns SDL window state or a no-window platform path.
- Whether RHI exists and whether a swapchain is required.
- Which runtime services are created.
- How JobSystem, resource loading, and shutdown behave without a window/render path.

## Module System Status

There is no current runtime module registry, topological module loader, or plugin-owned module injection path. Current initialization order is explicit C++ code in `Application::Create()`.

Planned module/system docs may describe dependency ordering, but Application must not claim those features as implemented until corresponding APIs and tests exist.
The RF-00 rendering plugin target is a manifest/version/lifecycle/extension-registry system. A
callback list or static-init registry is not an acceptable substitute for the future public plugin
contract.

## 设计决策

| 决策 | 理由 |
|---|---|
| Application remains the current top-level runtime owner | The engine has no separate module runtime owner yet; keeping ownership explicit avoids service locator drift. |
| Backend selection is resolved once in Application | Core owns persisted vocabulary, Platform owns surface intent, and RHI owns backend execution; one Application mapping object prevents Window/RHI drift without introducing reverse dependencies. |
| Startup gate and terminal authority are separate capabilities | Lower owners receive only a weak, contiguous-segment writer; bootstrap/Application composition retains the transaction terminal surface, preventing a render-path or UI owner from failing/readying the whole startup session. |
| Primary readiness consumes typed presentation facts | `FrameOutcome` preserves the exact submitted primary extent and not-present reason. Ready additionally requires current framebuffer equality and no pending resize; outer `Result::Ok` alone is never readiness evidence. |
| Pre-ready is a distinct loop mode | Suppressing ordinary input/action/fixed simulation prevents hidden startup retries from becoming an unobservable runtime. Timing state is reset at Ready, so waiting time is never replayed as fixed steps. |
| Render-path teardown separates cleanup from commit | Application owns a neutral `NormalExit` / `StartupFailed` / `RuntimeFailure` disposition and passes it in one shutdown context; product adapters translate it to local persistence policy without importing startup-transaction state. |
| `EngineContext` is borrowed and callback-scoped | Render paths need service access without reversing dependencies or extending lifetimes. |
| Shutdown keeps an explicit idle/safe-point boundary | Per-frame reuse already uses backend completion/common progress; target release additionally uses a GPU + WSI retirement ticket. Device-wide idle/drain remains confined to teardown, not normal frames. |
| Application owns the v0 JobSystem | Renderer CPU culling needs a real engine job substrate; ownership and explicit shutdown belong at the top-level runtime owner, not inside render paths. |
| Current loop is documented as single-threaded | Prevents stale Main/Render/Worker claims from leaking into current contracts. |
| SimulationDomain owns fixed-step dt/tick publication | Keeps simulation-system registration out of Application special cases and leaves render-frame interpolation alpha outside fixed-step execution. |
| Project mode is an Application boundary | `ApplicationDesc::projectPath` centralizes project manifest loading, project-owned engine config, `/project` VFS mount, and the borrowed `EngineContext::project` view so editor/runtime/tools do not invent local content-root conventions. |
| Project handoff identity is independently revalidated | Bootstrap supplies `expectedProjectId`, but Application still owns and reloads its project snapshot; comparing at that owner boundary closes manifest replacement between bootstrap validation and Platform startup. |
| No runtime module registry in v0 | CMake and explicit C++ initialization are the current source of truth. |
| `IRenderPath` remains an app adapter | The renderer-internal product abstraction is `IPipeline` / `PipelineInstance`; keeping `app::IRenderPath` at the Application boundary prevents app loop/event/output concerns from becoming renderer domain logic. |
| Render-path services use a closed runtime contract | A move-only owner plus typed variant profiles makes product lifecycle/physicalization combinations explicit at creation time and prevents frame-loop RTTI discovery or nullable capability matrices. |
| Frame orchestration is one phase transaction | An exhaustive phase-to-cleanup table centralizes RHI, lifecycle, and physicalized-resource disposition while preserving root/related error ordering. The transaction stays in Application until the render-domain snapshot and ownership gates in ADR 0002 exist. |

## 被依赖

- Runtime and editor executable entry points.
- Render path implementations.
- `foundation-lifetime.md` for current runtime ownership examples.
- Future worker-backed ECS/Application integration plans.

## CMake 目标

`duct_application` is a static library. It exposes the public Application API and privately wires core config/project manifests, platform, RHI dispatch, frame graph, GPU Runtime, JobSystem, resource, ECS, scene, camera, and render-path dependencies according to the current CMake target graph.

## 当前限制与后续计划

| Gap | Current v0 | Required before claiming final contract |
|---|---|---|
| JobSystem consumers | Application owns `duct_jobs`; scene preview culling uses it. ECS/resource/background consumers are not yet integrated. | Connect consumers through explicit scheduler/resource contracts, not ad hoc worker use. |
| ECS Scheduler parallel execution | Sequential stage DAG/access metadata integration is implemented; no worker dispatch. | Connect buckets to JobSystem only after system thread-safety/resource contracts are ready. |
| Dedicated Render thread | Not present. | Define ownership, frame snapshot, resize, and shutdown synchronization. |
| Async resource loading | Not a frame-stage contract. | JobSystem-backed load pipeline and explicit callback budget. |
| Full headless | `enableRendering=false` only skips RHI. | Dedicated init/shutdown paths and tests. |
| Module registry/plugin loading | Not present. | Explicit module API, manifest/version/lifecycle validation, extension registry, dependency validation, cycle detection, tests. |
| GPU deferred retirement | Per-frame resources use fence/common-progress retirement; presentation target release uses GPU + WSI tickets. Shutdown still uses `WaitIdle()` as an explicit safe point. | Full multi-queue timeline precision and non-shutdown product close policy. |
