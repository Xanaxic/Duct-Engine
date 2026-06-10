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

## Current State (Batch 4 — multi-stream)

- Code exists as `engine/ecs/ecb.h` and `engine/ecs/ecb.cpp` (part of
  `duct_ecs`).
- Commands are POD-ish records (op tag, entity, component type id, a
  type-erased owning payload blob, and raw apply/free function pointers) — no
  `std::function`, so there is no hidden callable state and replay order is
  fully determined by storage order.
- The buffer owns N **logical streams**. Batch 4 sequential execution records
  only into the owner stream (index 0). The recording API takes an optional
  `streamIndex` (default 0); an out-of-range index returns `Err(InvalidData)`
  instead of falling back to another stream.
- `Playback() -> Result<void>` merges streams deterministically (all of stream
  0 in submission order, then stream 1, …), applies every command, and
  **aggregates failures** — it returns `Err` with a per-command diagnostic
  (stream index, command index, op, component type id, entity index:generation)
  and preserves the first failed `World` operation's error code. The buffer is
  cleared after playback regardless of success so it is reusable next frame.
- Recording APIs (`CreateEntity`, `DestroyEntity`, `AddComponent`,
  `RemoveComponent`) return `Result<void>` so invalid stream mapping is visible
  at record time. `CreateEntity()` records a create command but does not return
  or reserve a stable future entity handle.
- Coalescing/merge rules in the "Playback Rules" table below are still **not**
  implemented; playback applies each recorded command in order.

The multi-stream shape exists now so a later parallel batch can map
`JobContext.workerIndex` to a stream without changing replay determinism; today
only stream 0 is used.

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

The current implementation does none of this coalescing; it applies each
recorded command in deterministic stream-merge order.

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

- The multi-stream command storage is **not** yet parallel-safe to record into
  concurrently; Batch 4 records only on the owner thread (stream 0).
- Do not ignore playback failures: `Playback()` returns `Result<void>` and
  callers (scheduler sync points) must check it.
- Do not mutate `World` structure directly from a system to avoid adding a sync
  point.
- Do not use entity names, record order, or runtime handles to emulate stable
  entity identity in ECB commands.

## Depended On By

- `ecs-scheduler.md` owns sync-point placement and worker-local merge policy.
- Scene, resource, and editor systems use ECB indirectly through scheduler
  execution contexts once planned scheduling exists.
