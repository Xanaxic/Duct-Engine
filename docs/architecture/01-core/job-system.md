---
id: job-system
layer: 1
title: Job System
status: planned
group: infrastructure
cmake_targets: []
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

Job System is the planned low-level execution substrate for CPU parallel work:
ECS systems, asset preparation, shader compilation, background tooling tasks,
and future renderer command recording helpers.

## Current State

- There is no current `duct_job_system` CMake target.
- There is no public JobSystem API, worker pool, job counter, `ParallelFor`, or
  shutdown contract in code.
- Existing ECS code runs through direct `System::OnUpdate()` calls and the v0
  `ECB` is a sequential `std::function<void(World&)>` queue.
- Existing threading docs describe target behavior; this document is the
  contract for the missing module, not evidence that it exists.

## Target Contract

| Area | Contract |
|---|---|
| Ownership | `Application` owns one JobSystem instance after core services initialize and shuts it down before services it may touch are destroyed. |
| Workers | Worker count is configurable, defaults to hardware concurrency minus reserved main/render capacity, and has a deterministic single-thread mode for tests. |
| Submission | Jobs are explicit callable units with optional debug names, priority, dependency counter, and cancellation token for discardable background work. |
| Counters | A `JobCounter` tracks unfinished work; waiting is allowed only at declared sync points or from worker-safe wait paths. |
| `ParallelFor` | Splits dense ranges into chunks; chunk size is explicit or auto-tuned, and the caller declares whether the body is read-only or write-partitioned. |
| Shutdown | `Shutdown()` rejects new submissions, drains or cancels queued work according to job policy, joins workers, and reports unfinished non-cancelable work as an error. |
| Debug hooks | Debug builds expose worker names, job names, dependency counters, queue depth, blocked waits, and long-running job diagnostics. |

## Substrate

The planned implementation does **not** hand-roll a work-stealing scheduler. The execution
substrate is the third-party library **enkiTS** (`enkits`, zlib license), linked PRIVATE behind the
`duct::jobs` facade so no enkiTS type appears in any public header.

Rationale:

- Native **pinned task** support maps directly to `main_thread_only` and render/transfer thread
  affinity requirements; hand-rolled and many alternative pools lack this.
- Small, explicit API surface keeps the `Result<T>`-converting facade thin while still guarding real
  invariants (thread ownership, pinned policy, shutdown drain) — consistent with the wrapper
  boundary rule in `AGENTS.md`.
- DAG expressiveness is intentionally **not** required from the substrate: the system-level DAG is
  derived in `ecs-scheduler.md` from declared component access, so a general task-graph framework
  (e.g. Taskflow) would be redundant capability.
- Fiber-based substrates (e.g. marl) are out of scope: the engine has no "block inside a task"
  requirement that would justify fiber stacks and platform-specific context-switch assembly.

This section records the decision only. `status` remains `planned` and `cmake_targets` remains empty
until `duct_jobs` actually lands. The phased adoption sequence (substrate → facade → Application
ownership → ECS scheduler foundation → opt-in parallelism) lives in
`docs/implementation/job-system-scheduler-foundation-plan.md`.

## API Shape

Planned API names are contractual placeholders, not implemented symbols:

```cpp
namespace duct::jobs {

class JobSystem {
public:
    auto Initialize(const JobSystemDesc&) -> Result<void>;
    auto Shutdown() -> Result<void>;

    auto Submit(JobDesc desc) -> Result<JobCounter>;
    auto ParallelFor(ParallelForDesc desc) -> Result<JobCounter>;
    auto Wait(JobCounter counter) -> Result<void>;
};

} // namespace duct::jobs
```

## Synchronization Rules

- Main-thread frame code may wait only at named frame sync points.
- Worker jobs must not wait while holding locks or owning mutable ECS/scene
  access.
- Jobs that touch GPU resources must marshal backend work to the owning render
  or transfer queue; workers do not call backend APIs directly.
- Job bodies must not capture frame-local or transient pointers beyond the
  counter lifetime.

## Anti-Shortcut Constraints

- Do not treat `std::async`, detached `std::thread`, or ad hoc thread pools as
  the engine JobSystem contract.
- Do not call current ECS or ECB code parallel-safe until this module exists and
  ECS access rules are enforced by scheduler metadata.
- Do not allow shutdown to silently drop non-cancelable jobs.
- Do not let job code persist runtime handles, pointers, or frame-local storage
  as long-lived state.

## Dependencies

- `core` provides `Result<T>`, diagnostics, memory primitives, atomics, and
  platform utilities.
- `threading-model.md` remains the global owner/thread matrix; this document
  defines the missing JobSystem module contract used by that matrix.

## Depended On By

- `ecs-scheduler.md` for system-level and range-level parallel execution.
- Resource, rendering, editor, and tooling docs may depend on this module once a
  real target/API exists.
