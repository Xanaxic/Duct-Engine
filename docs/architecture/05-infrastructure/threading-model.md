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

- `01-core/job-system.md` 是 planned CPU job substrate 的权威 contract。
- `01-core/ecs-scheduler.md` 是 planned ECS stage/DAG/ECB sync point 的权威 contract。
- `01-core/foundation-lifetime.md` 是 owner、borrowed、frame-local、shutdown 词汇的权威来源。

## 依赖

- `01-core/foundation-lifetime.md` - 服务 owner、borrowed context、shutdown 和 GPU retirement 规则。
- `01-core/job-system.md` - planned worker pool、job counter、`ParallelFor`、shutdown contract。
- `01-core/ecs-scheduler.md` - planned ECS stage DAG、access metadata、ECB sync point contract。
- `03a-rendering-rhi.md` / `03b-gpu-resource-bridge.md` - RHI/GPU bridge ownership and synchronization.
- `05-infrastructure/12-application.md` - 当前 v0 runtime owner 和 game loop。
- Audio、physics、networking、resource docs - 模块级线程需求；落地前必须回链本文和上述 planned contracts。

## 当前 v0 状态

| 区域 | 当前事实 | 不能声称 |
|---|---|---|
| Application loop | 单主线程驱动事件、输入、计时、render path tick、FrameGraph build/execute、present。 | 不能声称已有独立 Render 线程或 Main/Render 双线程管线。 |
| JobSystem | `duct_jobs` / `engine/jobs/` 已落地，提供 `JobSystem` facade、job counter、`ParallelFor`、single-thread mode、`PumpMainThreadJobs()` 和 pinned main-thread job 支持。它当前只是独立 L1 模块，`Application` 还没有创建/拥有它，ECS 也还没有消费它。 | 不能声称 runtime 已由 `Application` 启动/拥有 Job Workers，也不能把 `std::async`、detached thread 或 ad hoc pool 当作 engine JobSystem。 |
| ECS execution | `System::OnUpdate()` 仍是直接调用形态；当前 ECB 是顺序队列。 | 不能声称 System DAG、parallel bucket、access metadata 或 thread-local ECB 已实现。 |
| Resource loading | 当前 runtime state 拥有 VFS、AssetRegistry、ResourceRegistry；异步加载线程 contract 仍未落地。 | 不能声称资源加载已运行在 workers 或 fiber 上。 |
| GPU work | RHI device、GPUResourceBridge、render path 由 Application 拥有/借用；关闭路径使用 `WaitIdle()` 作为 v0 简化。 | 不能把 `WaitIdle()` 当作长期每帧释放策略。 |
| Audio/Network/Physics | 模块线程模型是后续 contract。 | 不能声称已有 engine-owned audio/network/physics threads。 |

## 当前 v0 线程所有权

| Object / Service | Owner thread | Access rule | Notes |
|---|---|---|---|
| `Application::Impl` | Main | Main only | 当前最外层 runtime owner。 |
| `ApplicationRuntimeState` | Main | Main only | 拥有 VFS、asset/resource registries、ECS World、SceneWorld、CameraSystem、GPUResourceBridge。 |
| `EngineContext` | Main callback scope | Borrowed only | 只在 `Tick()`、`BuildFrameGraph()`、resize callback、`Shutdown()` 调用期间有效；不得缓存 context 指针。 |
| Platform / Window / Input / Timer | Main | Main only | 事件和输入快照由 game loop 顺序更新。 |
| ECS World / SceneWorld | Main | Main only in v0 | planned parallel scheduler 之前不提供跨线程 component access contract。 |
| RHI Device | Main in v0 | Access through Application/render path call sequence | 当前没有独立 Render 线程；GPU backend-private 对象仍只能通过 RHI API 管理。 |
| GPUResourceBridge | Main in v0 | Borrowed by render paths through `EngineContext` | 销毁前必须满足 GPU work 已完成；v0 关闭路径使用 `RHIDevice::WaitIdle()`。 |
| Render path | Main | Called by game loop | Render path owns its own RHI-facing resources and must release them in `Shutdown()` or destructor. |

## Planned 线程索引

| Thread / Execution domain | Status | Owner / contract source | Planned purpose |
|---|---|---|---|
| Main | v0 | `12-application.md` | Game loop, platform events, input snapshots, frame timing, current render path execution, future scheduler owner sync points. |
| Render | planned | RHI / scene renderer docs + this document | Future frame graph execution, command recording coordination, submit/present ownership. |
| Job Workers | Batch 1 foundation only | `job-system.md` | `duct_jobs` can create worker threads when instantiated directly, but no runtime `Application` owner or ECS scheduler integration exists yet. CPU parallel work remains a future consumer path. |
| ECS Scheduler buckets | planned | `ecs-scheduler.md` | Deterministic stage DAG execution and ECB sync point ownership. |
| Transfer / upload | planned | GPU bridge/upload docs | Future upload queue and GPU resource transfer coordination. |
| Audio realtime callback | planned module contract | Audio docs | OS/device callback with no locks, no allocation, no blocking. |
| Network | planned module contract | Networking docs | Packet I/O and replicated-state handoff to Main. |
| Physics dedicated thread | planned optional mode | Physics docs | Later high-load fixed-step simulation; v0/future initial mode remains inline. |

## Planned JobSystem contract summary

The detailed planned contract lives in `01-core/job-system.md`. Threading-facing rules are:

- Batch 1 only lands the module and facade; Application ownership is still future work.
- Once runtime ownership lands, Application owns exactly one JobSystem instance.
- Worker count is configurable and has a deterministic single-thread mode for tests.
- Jobs use explicit counters; waits are allowed only at declared sync points or worker-safe wait paths.
- `mainThreadOnly` jobs are pumped only by the owning thread through `PumpMainThreadJobs()` or by waiting the pinned counter itself; owner waits for regular jobs must not implicitly run unrelated pinned work.
- Shutdown rejects new work, drains or cancels according to policy, joins workers, and reports unfinished non-cancelable work. Application ownership must call explicit `Shutdown()` on the JobSystem owner thread before destruction.
- Jobs must not retain frame-local pointers, borrowed `EngineContext` pointers, or runtime handles beyond their declared lifetime.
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
| `TS_Immutable` | Constructed once, then shared read-only. | Config/static cooked data candidates. |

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

This planned diagram is valid only after JobSystem, ECS Scheduler, and render-thread ownership are implemented.

## Synchronization rules

1. Do not wait while holding mutexes, registry write guards, ECS mutable views, or other owner-thread-only state.
2. Do not pass borrowed `EngineContext` pointers across async boundaries.
3. Do not store frame-local spans, pointers, command buffers, or transient allocator memory in jobs or persistent objects.
4. Do not modify ECS structure during system execution; planned mutation goes through ECB sync points.
5. Do not call Vulkan/RHI backend-private APIs from workers unless the relevant RHI document explicitly defines external synchronization.
6. Do not let audio realtime callbacks allocate, lock, perform blocking I/O, or call general engine services.
7. Do not let network or physics threads write gameplay/ECS state directly; they hand off snapshots/events to the owner domain.
8. GPU resource destruction requires fence/timeline retirement or v0 shutdown `WaitIdle()` as defined by `foundation-lifetime.md`.

## 反模式

| 反模式 | 理由 | 正确做法 |
|---|---|---|
| 将 planned JobSystem 文档当作当前代码事实 | 会误导资源、ECS、render path 并发设计。 | 在实现前标注 planned，并引用 `job-system.md`。 |
| 将 current sequential ECB 称为 parallel/thread-local ECB | 当前代码没有 scheduler metadata 和 worker ownership。 | 只把 parallel ECB 描述为 `ecs-scheduler.md` 的目标 contract。 |
| 在 async job 中缓存 `EngineContext` 或其中服务指针 | `EngineContext` 是 borrowed callback view，不延长生命周期。 | 保存 owner registry 能验证的 handle/cache，并声明失效策略。 |
| 用 `std::thread` 临时补一个 subsystem worker | 绕过 JobSystem shutdown、diagnostics、deterministic test mode。 | 先实现或计划 JobSystem 前置能力。 |
| Worker 直接创建/销毁 GPU backend object | 破坏 RHI/GPU bridge ownership and retirement rules。 | 通过 render/upload owner 域提交。 |
| 关闭时只依赖析构成员顺序表达跨模块 contract | public contract 不可依赖偶然布局。 | 在 Application/foundation lifetime 文档和 API 中声明 shutdown order。 |

## 设计决策

| 决策 | 理由 |
|---|---|
| 本文作为线程索引和边界文档，而非 JobSystem/ECS Scheduler 细节文档 | 避免三个文档互相复制后漂移；planned module contract 由对应文档负责。 |
| 当前 v0 明确为 Main-owned sequential runtime | 防止旧文档把 planned 双线程、worker、DAG、ECB 合并描述成已实现。 |
| 保留 planned Main/Render/Worker 方向 | 该方向仍符合现代 engine 架构，但必须以 JobSystem、scheduler metadata 和 lifetime contract 为前置。 |
| GPU release 规则回链 `foundation-lifetime.md` | GPU in-flight lifetime 是资源安全边界，不属于普通 CPU 线程同步。 |

## 被依赖

- `12-application.md` - game loop and Application ownership reference.
- `job-system.md` - planned worker execution substrate.
- `ecs-scheduler.md` - planned ECS parallel execution.
- Rendering, resource, physics, audio, networking docs - module-specific threading contracts must cite this boundary document.
