---
id: ecs-command-buffer
layer: 3
title: ECS Command Buffer
status: v0
group: runtime
cmake_targets: []
depends_on: [ecs]
depends_on_planned: [job-system]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: implements
---

# ECS Command Buffer

## Responsibility

Entity Command Buffer records structural ECS mutations requested during system
execution and applies them at explicit sync points so iteration remains valid.

Structural mutations include entity create/destroy and component add/remove.
Plain component field writes are not ECB commands; they are controlled by
scheduler access metadata.

## Current State

- Code exists as `engine/ecs/ecb.h` and `engine/ecs/ecb.cpp`.
- The v0 implementation stores `std::function<void(World&)>` commands in a
  single vector and plays them back sequentially in insertion order.
- `CreateEntity()` records a create command but does not return or reserve a
  stable future entity handle.
- `AddComponent`, `RemoveComponent`, and `DestroyEntity` ignore the `Result`
  returned by `World` operations during playback.
- There is no thread-local ECB, merge phase, command coalescing, sync-point
  guard, or scheduler integration yet.

## Target Contract

| Area | Contract |
|---|---|
| Recording | Systems may record structural mutations only through the ECB provided by the scheduler for the current stage. |
| Ordering | Playback is deterministic: stage order, scheduler bucket order, system registration order, then per-system command order. |
| Sync points | Playback occurs only at declared scheduler sync points, after all jobs that can read/write the affected World have completed. |
| Error policy | Playback returns `Result<void>` or a structured playback report; failed commands are not silently swallowed. |
| Iteration safety | No direct structural `World` mutation is allowed while a system is iterating component storage. |
| Threading | Planned worker ECBs are thread-local or system-local; merge happens on the scheduler owner thread before playback. |

## Playback Rules

Playback must validate before mutating when a command has preconditions that can
be checked cheaply. Once mutation begins, any later failure must leave a
diagnostic trail precise enough to identify the entity, component type, and
command source.

Planned merge/coalesce rules:

| Command sequence for same entity/component | Result |
|---|---|
| `Add<T>`, `Add<T>` | Keep first valid add, report duplicate if payloads differ. |
| `Add<T>`, `Remove<T>` before playback | Net no-op if the component did not exist before the sync point. |
| `Remove<T>`, `Add<T>` | Replace only if explicitly requested; default is an ordering conflict. |
| Any command, `DestroyEntity` | Destroy is terminal for that entity at the sync point. |
| `DestroyEntity`, later command | Later commands are dropped with a diagnostic in debug builds. |

The current v0 implementation does none of this coalescing; it remains a simple
sequential queue.

## World Access Rules

- `World::CreateEntity`, `DestroyEntity`, `AddComponent`, `RemoveComponent`, and
  `Clear` are structural writes.
- Structural writes during system execution must go through ECB unless the
  scheduler declares a sync point and no system is iterating the affected World.
- Component data writes are allowed only for components declared in the active
  system's write access set.
- Runtime `EntityHandle` values recorded in ECB commands are frame/runtime
  handles only; they are not persistent scene identity.

## Anti-Shortcut Constraints

- Do not call the current `std::function` queue parallel-safe.
- Do not ignore playback failures in future public contracts.
- Do not mutate `World` structure directly from a system to avoid adding a sync
  point.
- Do not use entity names, record order, or runtime handles to emulate stable
  entity identity in ECB commands.

## Depended On By

- `ecs-scheduler.md` owns sync-point placement and worker-local merge policy.
- Scene, resource, and editor systems use ECB indirectly through scheduler
  execution contexts once planned scheduling exists.
