---
id: ecs
layer: 3
title: ECS
status: v0
path: engine/ecs/
group: runtime
cmake_targets: [duct_ecs]
depends_on: [core]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: implements
---

# L3: ECS

## 职责

`duct_ecs` is the runtime entity/component storage layer built on EnTT. It owns `World`,
`EntityHandle`, component add/remove/get/query helpers, the v0 sequential `System` update model,
and the v0 Entity Command Buffer.

本文只描述 ECS storage/world basics. System DAG scheduling, JobSystem integration, ECB ordering
details, and scene/prefab persistent identity are split into smaller docs.

## 依赖

- `02-core-foundation.md` - core values, type registry, result/error utilities.
- `identity-handles.md` - runtime handle vs persistent ID boundary.
- `ecs-command-buffer.md` - structural mutation queue and playback contract.
- `ecs-scheduler.md` - planned system metadata, DAG, sync points, and parallel execution.
- `job-system.md` - planned worker execution foundation.
- `scene-identity-prefab.md` - scene/prefab persistent identity; not owned by ECS storage.
- EnTT - header-only ECS storage/query backend.

## 当前 v0

| Area | Current contract |
|---|---|
| Target | `duct_ecs`, depends on `duct_core`. |
| Entity | `EntityHandle` wraps EnTT runtime entity identity; it is not persistent scene identity. |
| World | Owns an `entt::registry` and exposes entity/component operations. |
| Components | Pure data. Component logic belongs in systems or higher-level modules. |
| Queries | `ForEachEntityWith`, `HasAllComponents`, `TryGetComponent`, and EnTT-backed views. |
| Systems | `System::OnUpdate()` runs sequentially via the ECS Scheduler; each system declares access through `DeclareAccess()`. |
| ECB | v0 command buffer queues structural changes and plays them back at explicit sync points. |
| Serialization bridge | ECS can cooperate with TypeRegistry/Serialization, but persistent scene identity belongs to Scene. |

## Split Documents

| Doc | Owns |
|---|---|
| `ecs-command-buffer.md` | Structural mutation queue, playback ordering, iteration safety, error policy. |
| `ecs-scheduler.md` | Planned stages, read/write metadata, DAG build, cycle errors, sync points. |
| `job-system.md` | Planned worker pool, counters, `ParallelFor`, shutdown, debug hooks. |
| `scene-identity-prefab.md` | `SceneEntityId`, prefab instance identity, override paths, save/editor boundary. |
| `14-serialization.md` | Versioned component serialization and schema evolution. |

## Entity And Component Rules

1. `EntityHandle` is runtime-only and scoped to its owning `World`.
2. Components are pure data: no update logic, hidden service access, GPU ownership, or file I/O.
3. Runtime component references to other entities use runtime handles only while the world is loaded.
4. Persistent scene/prefab/save references use `SceneEntityId` or another versioned persistent ID.
5. Systems may read/write components only through declared access once scheduler metadata lands.
6. Structural mutation during iteration must go through ECB or an explicit sync point.

## Current API Shape

```cpp
namespace duct::ecs {
class World {
public:
    auto CreateEntity() -> EntityHandle;
    auto DestroyEntity(EntityHandle entity) -> Result<void>;

    template <typename T, typename... Args>
    auto AddComponent(EntityHandle entity, Args&&... args) -> Result<std::reference_wrapper<T>>;

    template <typename T>
    auto RemoveComponent(EntityHandle entity) -> Result<void>;

    template <typename T>
    auto TryGetComponent(EntityHandle entity) -> T*;

    template <typename... Component, typename Fn>
    void ForEachEntityWith(Fn&& fn);
};

class System {
public:
    explicit System(World& world);
    virtual ~System() = default;
    virtual void OnUpdate() = 0;
    // Required: declare component/resource access + ordering for the scheduler.
    [[nodiscard]] virtual SystemAccess DeclareAccess() const = 0;
protected:
    World& world_;
};
}
```

The exact code API remains authoritative in `engine/ecs/*.h`; this snippet is an architecture sketch.

The sequential ECS Scheduler (`ecs-scheduler.md`) now consumes `DeclareAccess()`.
Batch 4 keeps ECS execution single-threaded: `duct_ecs` does **not** depend on
`duct_jobs`, and the scheduler does not dispatch `ParallelFor`. Parallel bucket
execution backed by `job-system.md` is a later batch.

## Planned Work

- Scheduler DAG parallel bucket dispatch and thread-safe system execution backed
  by `job-system.md` (sequential DAG, access metadata, cycle diagnostics, and
  ECB sync points are already implemented — see `ecs-scheduler.md`).
- Stronger ECB merge/playback semantics and explicit failure reporting.
- Persistent scene entity identity and prefab override support in Scene, not in ECS storage.

## 设计决策

| 决策 | 理由 |
|---|---|
| Use EnTT for storage | Avoids rebuilding mature sparse-set/view machinery and keeps focus on engine contracts. |
| Keep ECS independent from Rendering/Resource/Scene | ECS is a data foundation; higher layers consume ECS data. |
| Split scheduler and ECB docs | The old ECS doc mixed current storage with planned execution semantics. |
| Keep persistent identity outside `EntityHandle` | Runtime generation handles cannot support scene save/prefab/editor identity. |

## 被依赖

- `14-serialization.md` - serializes registered component data.
- `05-scene-world.md` and `scene-identity-prefab.md` - build scene identity and transform hierarchy on ECS.
- `03c-rendering-scene.md` - reads scene/render components for draw preparation.
- Gameplay/editor systems - run logic through ECS world and component queries.
