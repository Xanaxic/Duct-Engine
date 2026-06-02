---
id: ecs-scheduler
layer: 3
title: ECS Scheduler
status: planned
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

ECS Scheduler is the planned execution layer above `World` and `System`. It
turns registered systems plus declared access metadata into a deterministic
stage DAG, dispatches independent work in parallel through JobSystem, and owns
ECB sync points.

## Current State

- `System` currently exposes only `virtual void OnUpdate()`.
- `World` has no scheduler member, stage execution API, access guard, or
  system-registration API in current code.
- The current ECB is a sequential queue and is not integrated into system
  execution.
- Existing docs mention a System DAG as a design target; this document defines
  the missing contract.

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
| `before/after` | Explicit ordering edge within the same stage. |
| `requires_sync_point` | Forces ECB playback or other barrier before the next bucket. |
| `main_thread_only` | Runs on scheduler owner thread even when its access set is otherwise parallel-safe. |

Undeclared access is invalid. Systems do not discover new write access at
runtime.

## DAG Build

For each stage, scheduler build performs:

1. Validate all system IDs are unique in the stage.
2. Build explicit `before/after` edges.
3. Add conflict edges for write/write and read/write component or resource
   access.
4. Detect cycles and return `Result<SchedulerBuild>::Err` with the cycle path.
5. Topologically sort systems into deterministic buckets.
6. Insert sync buckets where ECB playback, resource transitions, or owner-thread
   barriers are required.

Bucket ordering is deterministic and does not depend on worker availability.

## Execution Contract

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
  fail scheduler build.
- Runtime system failure is reported through `Result<void>` in the planned API;
  v0 `System::OnUpdate()` has no such return path and therefore cannot satisfy
  the final contract.
- ECB playback failure at a sync point stops subsequent systems in that stage
  unless the stage is explicitly marked recoverable.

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
