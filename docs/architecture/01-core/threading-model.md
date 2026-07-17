---
id: threading-model
layer: 1
title: Threading Model
status: v0
group: infrastructure
cmake_targets: []
depends_on: [core, foundation-lifetime, job-system]
depends_on_planned: [ecs-scheduler]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# Threading Model

## 职责

本文定义 Duct Engine 的线程所有权词汇、当前 v0 线程边界、计划中的线程模型索引，以及跨线程访问的硬约束。

本文不再重复定义 JobSystem 或 ECS Scheduler 的完整 contract：

- `01-core/job-system.md` 是当前 v0 CPU job substrate 的权威 contract。
- `01-core/ecs-scheduler.md` 是 planned ECS stage/DAG/ECB sync point 的权威 contract。
- `01-core/foundation-lifetime.md` 是 owner、borrowed、frame-local、shutdown 词汇的权威来源。

## 依赖

- `01-core/foundation-lifetime.md` - 服务 owner、borrowed context、shutdown 和 GPU retirement 规则。
- `01-core/job-system.md` - current worker pool、job counter、`ParallelFor`、shutdown contract。
- `01-core/ecs-scheduler.md` - planned ECS stage DAG、access metadata、ECB sync point contract。
- `03a-rendering-rhi.md` / `03b-gpu-runtime.md` - RHI/GPU Runtime ownership and synchronization.
- `05-infrastructure/12-application.md` - 当前 v0 runtime owner 和 game loop。
- Audio、physics、networking、resource docs - 模块级线程需求；落地前必须回链本文和上述 planned contracts。

## 当前 v0 状态

| 区域 | 当前事实 | 不能声称 |
|---|---|---|
| Application loop | 单主线程驱动事件、输入、计时、render path tick、FrameGraph build/execute、present。 | 不能声称已有独立 Render 线程或 Main/Render 双线程管线。 |
| JobSystem | `duct_jobs` / `engine/jobs/` 已落地，提供 `JobSystem` facade、job counter、`ParallelFor`、single-thread mode、`PumpMainThreadJobs()` 和 pinned main-thread job 支持。`ApplicationRuntimeState` 当前拥有并启动一个 `JobSystem`；forward scene culling 是第一个 runtime consumer，Project Manager folder scan 是第一个 editor/tool consumer。 | 不能声称 ECS Scheduler、parallel ECS buckets、worker-backed resource loading 或 independent render-thread ownership 已实现，也不能把 `std::async`、detached thread 或 ad hoc pool 当作 engine JobSystem。 |
| ECS execution | ECS Scheduler 顺序版已落地（`duct_ecs` 的 `engine/ecs/scheduler.*`）：System 声明 access、scheduler 建 stage DAG、检测冲突/环、确定性分桶、**顺序执行**，并在 sync point 播放 multi-stream ECB。RF-05 forward runtime extraction 注册并在 pipeline `Extract()` 内运行这些 system。**并行 OFF**：scheduler 不调 `ParallelFor`，`duct_ecs` 不依赖 `duct_jobs`。 | 不能声称 parallel ECS bucket 已实现，或 scheduler 用 worker 执行 system。multi-stream ECB 当前只用 owner stream 0。 |
| Resource loading | 当前 runtime state 拥有 VFS、AssetRegistry、ResourceRegistry；异步加载线程 contract 仍未落地。 | 不能声称资源加载已运行在 workers 或 fiber 上。 |
| CVar config | `duct::config::CVarRegistry` is owner-thread only; workers read immutable `CVarSnapshot` values acquired from `CVarSnapshotStore`. | 不能让 worker 直接读 live CVar 或缓存 `CVarBase&` / `CVar<T>&` across frames. |
| Logging async sink | `duct::log::AsyncLogSink` owns a private worker thread for draining copied log entries to its wrapped sink. | 不能把 logging worker 当作 JobSystem worker、general task runner、resource async substrate, or detached fire-and-forget thread. |
| GPU work | RHI device、GpuRuntime、render path 由 Application 拥有/借用；关闭路径使用 `WaitIdle()` 作为 v0 简化。 | 不能把 `WaitIdle()` 当作长期每帧释放策略。 |
| Audio/Network/Physics | 模块线程模型是后续 contract。 | 不能声称已有 engine-owned audio/network/physics threads。 |

## 当前 v0 线程所有权

| Object / Service | Owner thread | Access rule | Notes |
|---|---|---|---|
| `Application::Impl` | Main | Main only | 当前最外层 runtime owner。 |
| `ApplicationRuntimeState` | Main | Main only | 拥有 JobSystem、VFS、asset/resource registries、ECS World、SceneWorld、CameraSystem、GpuRuntime。 |
| `EngineContext` | Main callback scope | Borrowed only | 只在 `Tick()`、`BuildFrameGraph()`、resize callback、`Shutdown()` 调用期间有效；不得缓存 context 指针。 |
| Platform / Window / Input / Timer | Main | Main only | 事件和输入快照由 game loop 顺序更新。 |
| JobSystem | Main owner; workers execute submitted jobs | Owner thread initializes, pumps main-thread jobs, waits at explicit sync points, and calls `Shutdown()` | Current consumers are scene preview culling and Project Manager folder discovery. Scan workers own copied path/index inputs and may publish only an operation result; they never borrow product/controller/context state. Other worker jobs must not touch ECS/resource/RHI directly unless a module contract says so. |
| CVar registry / snapshots | Registry owner thread; snapshots shared read-only | Registry register/unregister/set/load/save/build-snapshot are owner-thread only; workers acquire `std::shared_ptr<const CVarSnapshot>` and read copied values | Publish uses release semantics; acquire uses acquire semantics. `LoadConfigFromTOML()` commits startup snapshot values; later runtime `RequiresRestart` changes do not enter the active runtime snapshot. |
| Logging facade / sinks | Caller-owned; async sink owns its worker | `Init` / `AddSink` / `Flush` / `Shutdown` are synchronized; sink implementations must copy entries crossing thread boundaries | `AsyncLogSink` drains through explicit `Flush` / `Shutdown`; `EmergencyFlush()` is the crash path and must not rely only on the worker. |
| ECS World / SceneWorld | Main | Main only | scheduler 顺序执行已落地但仍单线程；parallel scheduler 之前不提供跨线程 component access contract。 |
| RHI Device | Main in v0 | Access through Application/render path call sequence | 当前没有独立 Render 线程；GPU backend-private 对象仍只能通过 RHI API 管理。 |
| GpuRuntime | Main in v0 | Borrowed by render paths through `EngineContext` | 销毁前必须满足 GPU work 已完成；v0 关闭路径使用 `RHIDevice::WaitIdle()`。 |
| Render path | Main | Called by game loop | Render path owns its own RHI-facing resources and must release them in `Shutdown()` or destructor. |

## Planned 线程索引

| Thread / Execution domain | Status | Owner / contract source | Planned purpose |
|---|---|---|---|
| Main | v0 | `12-application.md` | Game loop, platform events, input snapshots, frame timing, current render path execution, future scheduler owner sync points. |
| Render | planned | RHI / scene renderer docs + this document | Future frame graph execution, command recording coordination, submit/present ownership. |
| Job Workers | v0 Application-owned substrate | `job-system.md` + `12-application.md` | `duct_jobs` can create worker threads and is owned by Application; scene preview culling uses `ParallelFor`, and Project Manager folder discovery uses a cancellable regular job plus main-thread publish. ECS scheduler/resource consumers remain future. |
| Logging async worker | v0 Core-owned sink worker | `02-core-foundation.md` + this document | Optional per-sink drain worker for copied log entries only; not a general engine execution domain. |
| ECS Scheduler buckets | sequential (parallel planned) | `ecs-scheduler.md` | 顺序版已落地：确定性 stage DAG 执行 + ECB sync point 所有权。parallel bucket dispatch 仍是 planned。 |
| Transfer / upload | planned | GPU Runtime/upload docs | Future upload queue and GPU resource transfer coordination. |
| Audio realtime callback | planned module contract | Audio docs | OS/device callback with no locks, no allocation, no blocking. |
| Network | planned module contract | Networking docs | Packet I/O and replicated-state handoff to Main. |
| Physics dedicated thread | planned optional mode | Physics docs | Later high-load fixed-step simulation; v0/future initial mode remains inline. |

## JobSystem contract summary

The detailed current/future contract lives in `01-core/job-system.md`. Threading-facing rules are:

- Application owns exactly one runtime `JobSystem` instance through `ApplicationRuntimeState`.
- Worker count is configurable and has a deterministic single-thread mode for tests.
- Jobs use explicit counters; waits are allowed only at declared sync points or worker-safe wait paths.
- `mainThreadOnly` jobs are pumped only by the owning thread through `PumpMainThreadJobs()` or by waiting the pinned counter itself; owner waits for regular jobs must not implicitly run unrelated pinned work.
- Shutdown rejects new work, drains or cancels according to policy, joins workers, and reports unfinished non-cancelable work. Application ownership must call explicit `Shutdown()` on the JobSystem owner thread before destruction.
- Jobs must not retain frame-local pointers, borrowed `EngineContext` pointers, or runtime handles beyond their declared lifetime.
- Project Manager scan jobs receive owned path/index snapshots; generation and index revision are validated by the main-thread product/controller owners before atomic persistence and live-index swap.
- GPU backend work must be marshalled to the owning render/transfer domain; workers do not call backend APIs directly.

## Planned ECS Scheduler contract summary

The detailed planned contract lives in `01-core/ecs-scheduler.md`. Threading-facing rules are:

- Every scheduled system declares `reads<T>`, `writes<T>`, resource access, ordering edges, and main-thread-only requirements.
- Scheduler build creates deterministic stage buckets and fails on cycles or undeclared access.
- Systems in one bucket may run in parallel only when metadata proves no conflicts.
- Structural ECS mutation occurs through ECB and is played back at declared sync points.
- `PreRender` completion is the renderer-facing consistency boundary.
- Until this scheduler exists, ECS and ECB docs must describe parallel execution as planned, not current behavior.

## Cross-thread access levels

These levels are design vocabulary, not automatic current implementation:

| Level | Meaning | Current use |
|---|---|---|
| `TS_None` | Only owner thread may access. | Most v0 runtime services. |
| `TS_ReadOnly` | Any declared reader may read; owner writes only at sync points. | Planned ECS/resource snapshots. |
| `TS_Atomic` | Access only through atomic operations or immutable snapshots. | Planned counters, flags, CVar snapshots. |
| `TS_Mutex` | Access requires explicit guard ownership. | Planned registries/queues when lock-free is not suitable. |
| `TS_Immutable` | Constructed once, then shared read-only. | `CVarSnapshot` values, config/static cooked data candidates. |

## Planned frame interaction

Current v0 does this work on Main. The planned split is:

```text
Main:
  PollEvents
  BeginFrame
  ECS Scheduler stages
  PreRender sync point
  resource callbacks / frame cleanup

Render:
  wait for PreRender snapshot
  build/execute frame graph
  submit/present

Job Workers:
  ECS buckets, asset preparation, shader/tool jobs, optional command helpers
```

This planned diagram is valid only after ECS Scheduler and render-thread ownership are implemented. The JobSystem substrate already exists, but it does not by itself imply parallel ECS execution or render-thread ownership.

## Synchronization rules

1. Do not wait while holding mutexes, registry write guards, ECS mutable views, or other owner-thread-only state.
2. Do not pass borrowed `EngineContext` pointers across async boundaries.
3. Do not store frame-local spans, pointers, command buffers, or transient allocator memory in jobs or persistent objects.
4. Workers must read config through an acquired immutable `CVarSnapshot`; they must not call
   `CVarRegistry` or retain live `CVarBase&` / `CVar<T>&`.
5. Logging async sinks must copy owned log-entry data before enqueue; they must not retain borrowed
   `LogEntry::category` / `file` pointers across the worker boundary.
6. Do not modify ECS structure during system execution; planned mutation goes through ECB sync points.
7. Do not call Vulkan/RHI backend-private APIs from workers unless the relevant RHI document explicitly defines external synchronization.
8. Do not let audio realtime callbacks allocate, lock, perform blocking I/O, or call general engine services.
9. Do not let network or physics threads write gameplay/ECS state directly; they hand off snapshots/events to the owner domain.
10. GPU resource destruction requires fence/timeline retirement or v0 shutdown `WaitIdle()` as defined by `foundation-lifetime.md`.

## 反模式

| 反模式 | 理由 | 正确做法 |
|---|---|---|
| 把 JobSystem v0 当作完整 scheduler | 会误导资源、ECS、render path 并发设计。 | 区分当前 `duct_jobs` substrate / Application ownership 与未来 ECS Scheduler、resource async、render-thread contracts。 |
| 将 current sequential ECB 称为 parallel/thread-local ECB | 当前代码没有 scheduler metadata 和 worker ownership。 | 只把 parallel ECB 描述为 `ecs-scheduler.md` 的目标 contract。 |
| 在 async job 中缓存 `EngineContext` 或其中服务指针 | `EngineContext` 是 borrowed callback view，不延长生命周期。 | 保存 owner registry 能验证的 handle/cache，并声明失效策略。 |
| Worker 直接读 live CVar registry | live registry owns mutable pointers and unregisters on CVar destruction; references can race or dangle. | Main/owner publishes `CVarSnapshot`; workers acquire and read immutable copied values. |
| 把 logging async worker 当作通用后台线程 | 它只服务一个 sink 的 copied log queue，shutdown/error reporting contract 与 JobSystem 不同。 | 需要通用并发时使用/扩展 JobSystem 或对应模块 contract。 |
| 用 `std::thread` 临时补一个 subsystem worker | 绕过 JobSystem shutdown、diagnostics、deterministic test mode。 | 先实现或计划 JobSystem 前置能力。 |
| Worker 直接创建/销毁 GPU backend object | 破坏 RHI/GPU Runtime ownership and retirement rules。 | 通过 render/upload owner 域提交。 |
| 关闭时只依赖析构成员顺序表达跨模块 contract | public contract 不可依赖偶然布局。 | 在 Application/foundation lifetime 文档和 API 中声明 shutdown order。 |

## 设计决策

| 决策 | 理由 |
|---|---|
| 本文作为线程索引和边界文档，而非 JobSystem/ECS Scheduler 细节文档 | 避免三个文档互相复制后漂移；module contract 由对应文档负责。 |
| 当前 v0 明确为 Main-owned sequential runtime | 防止旧文档把 planned 双线程、worker、DAG、ECB 合并描述成已实现。 |
| 保留 planned Main/Render/Worker 方向 | 该方向仍符合现代 engine 架构，但必须以 JobSystem、scheduler metadata 和 lifetime contract 为前置。 |
| GPU release 规则回链 `foundation-lifetime.md` | GPU in-flight lifetime 是资源安全边界，不属于普通 CPU 线程同步。 |

## 被依赖

- `12-application.md` - game loop and Application ownership reference.
- `job-system.md` - current worker execution substrate.
- `ecs-scheduler.md` - planned ECS parallel execution.
- Rendering, resource, physics, audio, networking docs - module-specific threading contracts must cite this boundary document.
