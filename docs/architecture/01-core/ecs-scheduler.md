---
id: ecs-scheduler
layer: 3
title: ECS Scheduler
status: v0
group: runtime
cmake_targets: []
depends_on: [ecs, ecs-command-buffer]
depends_on_planned: [job-system]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: implements
---

# ECS Scheduler

## Responsibility

ECS Scheduler is the execution layer above `World` and `System`. It turns
registered systems plus declared access metadata into a deterministic stage DAG,
detects read/write conflicts and cycles, owns ECB sync points, and executes
systems. Parallel dispatch through JobSystem is a planned extension; the current
implementation executes sequentially.

## Current State (Batch 4 — sequential subset)

The sequential subset is implemented in `engine/ecs/scheduler.{h,cpp}` (part of
`duct_ecs`):

- `System` now declares access via `[[nodiscard]] SystemAccess DeclareAccess()`
  (pure virtual — every system states its access explicitly).
- `Scheduler` provides `RegisterSystem(Stage, System&) -> SystemId`,
  `AddDependency(SystemId before, SystemId after) -> Result<void>`,
  `Build() -> Result<void>`, and `Execute() -> Result<void>`.
- `Build()` validates ids, adds explicit `before`/`after`,
  orchestration-level `AddDependency`, and conflict edges, detects cycles
  (returning the cycle path), and computes deterministic buckets.
- `Execute()` runs buckets sequentially and plays back the scheduler-owned ECB at
  sync points, propagating playback errors.
- The four existing systems (`ComputeWorldTransforms`, `CameraSystem`,
  `RenderCameraSystem`, `RenderLightingSystem`) are registered with the scheduler
  owned by the RF-05 forward scene runtime and run inside pipeline `Extract()`.

**Not yet implemented (Batch 5):** parallel bucket execution. The scheduler does
**not** call `JobSystem::ParallelFor` and `duct_ecs` does **not** depend on
`duct_jobs`. Buckets are structured so conflict-free, non-`mainThreadOnly`
buckets can later be dispatched in parallel without changing the access
contract. The "Execution Contract" section below describes that planned parallel
behavior; today every bucket runs on the owner thread in `SystemId` order.


## Stages

The scheduler uses fixed frame stages so dependencies and sync points are
auditable:

| Stage | Purpose |
|---|---|
| `PreUpdate` | Input snapshots, time, transient cleanup, script/event ingress. |
| `Update` | Gameplay, AI, animation inputs, high-level state machines. |
| `PostUpdate` | Transform propagation, physics writeback, scene spatial updates. |
| `PreRender` | Visibility, LOD, render-data extraction inputs. |
| `EndFrame` | Deferred cleanup, callback dispatch, diagnostics, frame-local retirement. |

Stages are ordered. A system cannot run in more than one stage unless registered
as separate system instances with independent metadata.

## Access Metadata

Every scheduled system must declare:

| Metadata | Meaning |
|---|---|
| `reads<T>` | System may read component `T`; multiple readers can run together. |
| `writes<T>` | System may mutate component `T`; conflicts with all readers/writers of `T`. |
| `reads_resource<R>` | System reads a singleton/service/resource snapshot. |
| `writes_resource<R>` | System mutates a singleton/service/resource owned by the scheduler stage. |
| `before/after` | System-declared explicit ordering edge within the same stage. |
| `requires_sync_point` | Forces ECB playback or other barrier before the next bucket. |
| `main_thread_only` | Runs on scheduler owner thread even when its access set is otherwise parallel-safe. |

Undeclared access is invalid. Systems do not discover new write access at
runtime.

## DAG Build

For each stage, scheduler build performs:

1. Validate all system IDs are unique in the stage.
2. Build explicit system-declared `before/after` and scheduler-owned
   `AddDependency` orchestration edges.
3. Add conflict edges for write/write and read/write component or resource
   access.
4. Detect cycles and return `Result<SchedulerBuild>::Err` with the cycle path.
5. Topologically sort systems into deterministic buckets.
6. Insert sync buckets where ECB playback, resource transitions, or owner-thread
   barriers are required.

Bucket ordering is deterministic and does not depend on worker availability.

## Execution Contract

> The parallel parts below (same-bucket concurrency, `JobCounter` waits) are the
> **planned** Batch 5 behavior. In the current sequential subset, all systems in
> a bucket run sequentially on the calling thread in `SystemId` order, and sync points play back
> the ECB between buckets.

- Systems in the same bucket may run in parallel only when their access sets do
  not conflict and none is marked `main_thread_only`.
- A system receives an execution context containing `World` read/write views
  permitted by metadata and an ECB for structural mutations.
- Direct structural mutation of `World` during system execution is forbidden.
- Scheduler waits for the current bucket's `JobCounter` before advancing to the
  next bucket or sync point.
- `PreRender` completion is the boundary after which renderer-facing readers may
  observe a consistent ECS snapshot.

## Error Policy

- Registration errors, missing metadata, unknown dependencies, and DAG cycles
  fail scheduler build (`Build() -> Result<void>::Err` with a message; cycle
  errors include the cycle path).
- Runtime system failure: `System::OnUpdate()` returns `void`; systems expose an optional
  `LastError()`. After execution and ECB playback succeed, `Scheduler::Execute()` returns the
  first system error in registration order. System errors do not skip later systems; ECB failure
  retains priority. `SimulationDomain::Step()` delegates this result instead of keeping a second
  system list. `mainThreadOnly` is metadata for future parallel scheduling; the current sequential
  executor does not implement a separate dispatch policy for that flag.
- ECB playback failure at a sync point makes `Execute()` return `Err` and stops
  subsequent systems in the run (unless a stage is explicitly marked
  recoverable, which is not yet supported).

## Anti-Shortcut Constraints

- Do not infer access sets from template queries as the only public contract;
  systems must declare access explicitly for review and tooling.
- Do not parallelize systems that mutate `World` structure without an ECB sync
  point.
- Do not add hidden global service writes that bypass scheduler resource access
  metadata.
- Do not claim determinism if bucket order depends on OS thread scheduling.

## Depended On By

- Scene systems for transform, hierarchy, visibility, and streaming update
  ordering.
- Future physics, animation, scripting, editor, and save snapshot systems.
