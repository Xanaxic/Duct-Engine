---
id: job-system
layer: 1
title: Job System
status: v0
path: engine/jobs/
group: infrastructure
cmake_targets: [duct_jobs]
depends_on: [core]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# Job System

## Responsibility

Job System is the current v0 low-level execution substrate for CPU parallel
work. It already provides the engine-owned worker facade used by renderer CPU
culling, and remains the planned substrate for ECS systems, asset preparation,
shader compilation, background tooling tasks, and future renderer command
recording helpers.

## Current State

- `engine/jobs/` now exists and builds as `duct_jobs`.
- Public facade symbols exist in `duct::jobs`: `JobSystem`, `JobSystemDesc`,
  `JobContext`, `JobDesc`, `ParallelForDesc`, `JobCounter`, `Submit`,
  `ParallelFor`, `PumpMainThreadJobs`, `Wait`, `IsComplete`, `Initialize`,
  `Shutdown`, `WorkerCount`, `IsInitialized`, `SlotCount`, `FreeSlotCount`, and
  `FailedSlotCount`.
- The v0 facade is backed by PRIVATE-linked **enkiTS** and keeps enkiTS types
  out of public headers.
- The module has focused unit tests for lifecycle, pre-init rejection,
  shutdown rejection/drain behavior, `ParallelFor` correctness, and
  single-thread determinism.
- `ApplicationRuntimeState` owns one `JobSystem`, initializes it during
  `Application::Create()`, exposes it through borrowed `EngineContext`, and
  explicitly calls `Shutdown()` after render paths are shut down.
- `scene_renderer::CullingSystem` is the first runtime consumer: it uses
  `JobSystem::ParallelFor` over collected AABB arrays, then returns an owning
  `ViewCullingResult` that `RenderSceneSource` publishes into `RenderSceneFrame`.
- Project Manager Scan Folder is the first editor/tool consumer. Its product
  session submits an owned path/index snapshot, cooperatively cancels through
  operation-owned atomic state, and publishes the completed draft on the main
  thread only after generation and live index revision checks.
- ECS scheduler and resource loading do **not** consume the Application-owned
  instance yet. Runtime ECS execution is still direct
  `System::OnUpdate()` calls and the v0 `ECB` remains a sequential
  `std::function<void(World&)>` queue.

## Current v0 subset

| Area | Current v0 subset |
|---|---|
| Ownership | `ApplicationRuntimeState` owns one `JobSystem`, initializes it before render path creation, lends it through `EngineContext`, and calls explicit `Shutdown()` after render path / culling systems are gone. Direct tests and tools may still instantiate their own local `JobSystem`. |
| Workers | `JobSystem::Initialize()` creates an enkiTS scheduler when `singleThread == false`; `WorkerCount()` reports total task threads including the owner thread. |
| Single-thread mode | `singleThread = true` runs regular jobs synchronously on the submitting thread and returns completed counters for deterministic tests. Regular submit still requires the owning thread or a nested body already executing for this instance; `mainThreadOnly` remains owner-thread-only. An unregistered thread is rejected in both cases. |
| Submission | `Submit(JobDesc)` accepts regular jobs and `mainThreadOnly` jobs; the latter map to enkiTS pinned tasks on the owning thread. Regular jobs and `ParallelFor` may only be submitted from the owning thread or from a worker currently executing a job for **this** `JobSystem`. enkiTS `GetThreadNum()` is a process-wide thread-local index, not instance identity, so it is not the admission check. An unregistered thread or another `JobSystem`'s worker is rejected with `JobSubmitFailed`. `mainThreadOnly` jobs carry their target thread and may be submitted from other threads. Project Manager scan submits a regular job whose callable owns all filesystem inputs and shares only operation-owned cancellation/result state. |
| Main-thread pump | `PumpMainThreadJobs()` is the explicit owner-thread pump for pinned work. `Wait()` pumps pinned work only when the waited counter itself requires owner-thread pump; owner waits for regular jobs do not implicitly execute unrelated pinned work. Non-owner waits on unfinished `mainThreadOnly` jobs return an error instead of executing them on the wrong thread. |
| Range work | `ParallelFor(ParallelForDesc)` submits dense-range work with caller-controlled `grainSize` or implementation-default partitioning when `grainSize == 0`. The contract is full coverage without overlap; callback chunk count is not stable API. |
| Counters | `JobCounter` is an 8-byte pure value handle `{index, generation}`. Completion is resolved by `JobSystem`, not by the handle itself. Null or stale counters are treated as already complete. `IsComplete` reports only that the task body finished; a body that threw is still complete, and that counter keeps its recorded failure until `Wait()` consumes it. |
| Scratch allocator | Every job body receives `JobContext { workerIndex, scratchAllocator }`; the pointer is a borrowed per-worker `ScratchAllocator` owned by `JobSystem`, not the process default allocator. Regular jobs, `mainThreadOnly` jobs, single-thread inline jobs, and each `ParallelFor` chunk run inside a scratch scope that restores the pre-callback mark after the callback, including exception paths. |
| Shutdown | `Shutdown()` flips the system into submit-rejecting mode, waits for accepted work plus active `Wait()` / pump calls to drain, and returns an error if unfinished non-cancelable work remains. Single-thread inline work is counted as active accepted work until the body exits. Failed slots are deliberately not recycled by completion scanning, so a failure that no caller waited on is still reported by `Shutdown()` as `JobExecutionFailed` instead of disappearing. |
| Destructor | `~JobSystem()` is last-resort cleanup only. Call explicit `Shutdown()` on the owning thread and check its `Result`; if destructor-driven shutdown would require the owner thread or reports failure, the facade terminates instead of silently destroying scheduler state. |
| Execution failure | Job bodies should not throw. If a body does throw, the facade catches the exception, records the slot as failed, and reports `JobExecutionFailed` from `Submit`/`ParallelFor` inline paths, `Wait()`, or `Shutdown()` when unobserved failed work remains. A worker or pinned counter keeps reporting the recorded failure until `Wait()` consumes it; `PumpMainThreadJobs()` reports a completed pinned failure on every call in that window. The repeated report is intentional: the failure cannot be dropped without losing it. |
| Errors | Public failures use `Result<T>` and Batch 1 job-specific `ErrorCode` values (`JobSystemNotInitialized`, `JobSystemAlreadyInitialized`, `JobSystemShuttingDown`, `JobSubmitFailed`, `JobWaitFailed`, `JobExecutionFailed`). |

## Future target

| Area | Contract |
|---|---|
| Ownership | Broader runtime policy still needs integration with module registry, phase guards, and scheduler sync points. |
| Workers | Worker count remains configurable and coordinated with reserved main/render capacity once scheduler/render-thread ownership exists. |
| Submission | Jobs are explicit callable units with optional debug names, priority, dependency counter, and cancellation token for discardable background work. Batch 1 does **not** implement priority, dependency counters, or cancellation tokens yet. |
| Counters | A `JobCounter` tracks unfinished work; waiting is allowed only at declared sync points or from worker-safe wait paths. |
| `ParallelFor` | Splits dense ranges into chunks; future scheduler/resource consumers may also declare read-only vs write-partitioned access metadata. |
| Shutdown | `Shutdown()` rejects new submissions, drains or cancels queued work according to job policy, joins workers, and reports unfinished non-cancelable work as an error. |
| Debug hooks | Debug builds expose worker names, job names, dependency counters, queue depth, blocked waits, and long-running job diagnostics. Batch 1 does **not** expose these hooks yet. |

## Substrate

The implementation does **not** hand-roll a work-stealing scheduler. The execution substrate is the
third-party library **enkiTS** (`enkits`, zlib license), linked PRIVATE behind the `duct::jobs`
facade so no enkiTS type appears in any public header.

Rationale:

- Native **pinned task** support maps directly to `main_thread_only` and render/transfer thread
  affinity requirements; hand-rolled and many alternative pools lack this.
- Small, explicit API surface keeps the `Result<T>`-converting facade thin while still guarding
  real invariants (thread ownership, pinned policy, counter ownership model, shutdown drain) —
  consistent with the wrapper boundary rule in `AGENTS.md`.
- DAG expressiveness is intentionally **not** required from the substrate: the system-level DAG is
  derived in `ecs-scheduler.md` from declared component access, so a general task-graph framework
  (e.g. Taskflow) would be redundant capability.
- Fiber-based substrates (e.g. marl) are out of scope: the engine has no "block inside a task"
  requirement that would justify fiber stacks and platform-specific context-switch assembly.

This section records both the substrate decision and the current isolation boundary:
`duct_jobs` exists, Application ownership has landed, renderer CPU culling is the first runtime
consumer, and Project Manager folder discovery is the first editor/tool consumer. ECS scheduler and
resource consumers still land in later batches.

## API Shape

Batch 1 public API shape:

```cpp
namespace duct::jobs {

class JobSystem {
public:
    auto Initialize(const JobSystemDesc&) -> Result<void>;
    auto Shutdown() -> Result<void>;
    [[nodiscard]] bool IsInitialized() const noexcept;
    [[nodiscard]] std::uint32_t WorkerCount() const noexcept;

    auto Submit(JobDesc desc) -> Result<JobCounter>;
    auto ParallelFor(ParallelForDesc desc) -> Result<JobCounter>;
    auto PumpMainThreadJobs() -> Result<void>;
    auto Wait(JobCounter counter) -> Result<void>;
    [[nodiscard]] bool IsComplete(const JobCounter& counter) const noexcept;
};

} // namespace duct::jobs
```

`JobSystemDesc::scratchArenaBytes` configures the capacity of each per-worker scratch arena and
defaults to 1 MiB. A zero capacity is rejected during `Initialize()`. Scratch overflow is `Fatal`
and never falls back to `DefaultAllocator`.

## Synchronization Rules

- Main-thread frame code may wait only at named frame sync points.
- Regular job submission and `ParallelFor` stay on the owning thread or a worker whose
  executing job belongs to this `JobSystem`; an unregistered thread or another instance's
  worker marshals through the owner instead of adding work directly.
- Main-thread-only jobs progress only when the owning thread calls
  `PumpMainThreadJobs()` or waits the pinned counter itself; owner waits for
  regular jobs must not implicitly pump unrelated pinned work.
- Worker jobs must not wait while holding locks or owning mutable ECS/scene
  access.
- Jobs that touch GPU resources must marshal backend work to the owning render
  or transfer queue; workers do not call backend APIs directly.
- Job bodies must not capture frame-local, scratch, or transient pointers beyond the
  current callback/chunk lifetime. `scratchAllocator` memory is shorter-lived than the
  `JobCounter`: it is reset when that job body or `ParallelFor` chunk returns, not when the
  caller later observes completion.
- Nested scratch scopes are valid only inside the same job/chunk and same worker slot. `workerIndex`
  may be reused by later jobs after the previous callback's scratch mark has been restored.

## Anti-Shortcut Constraints

- Do not treat `std::async`, detached `std::thread`, or ad hoc thread pools as
  the engine JobSystem contract.
- Do not call current ECS or ECB code parallel-safe just because `duct_jobs`
  exists. ECS access rules still require scheduler metadata and sync points.
- Do not allow shutdown to silently drop non-cancelable jobs.
- Do not let job code persist runtime handles, pointers, or frame-local storage
  as long-lived state.
- Do not use enkiTS `GetThreadNum()` as JobSystem instance identity; it is a process-wide
  thread-local index shared across schedulers.

## Dependencies

- `core` provides `Result<T>`, diagnostics, memory primitives, atomics, and
  platform utilities.
- `threading-model.md` remains the global owner/thread matrix; this document
  records the current `duct_jobs` subset and the remaining scheduler/runtime
  gaps used by that matrix.

## Depended On By

- `12-application.md` owns and shuts down the runtime `JobSystem`.
- `03c-rendering-scene.md` uses `ParallelFor` in renderer CPU culling.
- `ecs-scheduler.md` for system-level and range-level parallel execution.
- Resource, editor, and tooling docs may depend on this module when their
  concrete consumer contracts land.
