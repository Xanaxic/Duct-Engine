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
the v0 Entity Command Buffer, and the fixed-step `SimulationDomain` wrapper over the scheduler.

本文只描述 ECS storage/world basics. System DAG scheduling, JobSystem integration, ECB ordering
details, and scene/prefab persistent identity are split into smaller docs.

## 依赖

- `02-core-foundation.md` - core values, type registry, result/error utilities.
- `identity-handles.md` - runtime handle vs persistent ID boundary.
- `ecs-command-buffer.md` - structural mutation queue and playback contract.
- `ecs-scheduler.md` - current sequential system metadata, DAG, sync points, and planned parallel execution.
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
| Queries | `ForEachEntityWith`, `HasEntitiesWith`, `HasAllComponents`, `TryGetComponent`, `ForEachComponentOnEntity`, and EnTT-backed views. The component enumeration exposes the existing `ComponentTypeId` domain without leaking EnTT. |
| Snapshot codecs | `ComponentSnapshotRegistry` registers explicit fallible component codecs by the existing `ComponentTypeIdOf<T>()`; diagnostic identity is read-only and process-local, never a persistent format identity. The registration catalog is copyable so a cloned scene inherits extension codecs; captured component payloads remain move-only. |
| Systems | `System::OnUpdate()` runs sequentially via the ECS Scheduler; each system declares access through `DeclareAccess()` and may surface deferred failure through `LastError()`. |
| SimulationDomain | Fixed-step scheduler owner that publishes `SimulationStep.fixedDeltaSeconds/tick`, executes registered simulation systems, and returns the first scheduler/system error. |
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

    template <typename T, typename... Args>
    auto GetOrCreateSingleton(Args&&... args) -> T&;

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
    // Optional deferred failure channel for nullary OnUpdate systems.
    [[nodiscard]] virtual auto LastError() const -> Result<void>;
protected:
    World& world_;
};

class SimulationDomain {
public:
    explicit SimulationDomain(World& world);
    auto RegisterSystem(Stage stage, System& system) -> SystemId;
    auto Build() -> Result<void>;
    auto Step(float fixedDeltaSeconds, std::uint64_t tick) -> Result<void>;
};
}
```

The exact code API remains authoritative in `engine/ecs/*.h`; this snippet is an architecture sketch.

The sequential ECS Scheduler (`ecs-scheduler.md`) now consumes `DeclareAccess()`.
Batch 4 keeps ECS execution single-threaded: `duct_ecs` does **not** depend on
`duct_jobs`, and the scheduler does not dispatch `ParallelFor`. Parallel bucket
execution backed by `job-system.md` is a later batch.

`SimulationDomain` deliberately lives in `duct_ecs` rather than Application: it is the shared
execution boundary for fixed-step systems, it already depends only on `duct_core` time primitives,
and it prevents each upper-layer subsystem from inventing its own scheduler/tick publication path.

## ComponentInspectorRegistry (read-only type-erased access)

`ComponentInspectorRegistry` is a small read-only foundation that lets non-template
code (the editor Inspector) fetch a component instance by its reflection type hash,
without exposing the World's private EnTT registry or hardcoding component types.

```cpp
struct ComponentInstanceView {        // borrowed, frame-local; never stored across frames
    const void* instance = nullptr;   // null + Ok == entity valid but lacks the component
    std::uint64_t typeHash = 0;
};

class ComponentInspectorRegistry {
public:
    template <typename T> auto RegisterComponent(std::uint64_t typeHash) -> Result<void>;
    auto RegisterAccessor(std::uint64_t typeHash, Accessor) -> Result<void>;
    auto GetInstance(const World&, EntityHandle, std::uint64_t typeHash) const
        -> Result<ComponentInstanceView>;
};
```

Each accessor internally wraps the existing typed `World::GetComponent<T>() const`,
so this adds no new path into ECS storage — it only erases the static type. Error
contract is deliberately distinct:

- unregistered type hash → `Err(ComponentTypeNotFound)` (a contract bug, never silent)
- valid entity without the component → `Ok(empty view)` (normal: skip it)
- invalid/stale entity → `Err(EntityNotFound)` (propagated from World)

Ownership of the registry lives at the editor boundary (`ReflectionContext`
in `duct_editor_framework`), not as a global; see `11-editor.md`. Editor panel
view models consume the reflection seam and render through DGUI; no standalone
`duct_editor_ui` renderer remains.

## ComponentEditorRegistry (mutable type-erased access)

`ComponentEditorRegistry` is the explicit mutable counterpart used by the
writeable editor Inspector path. It mirrors the read-only registry's lookup
contract, but returns `MutableComponentInstanceView { void* instance, typeHash }`
and wraps the non-const `World::GetComponent<T>()` overload.

The two registries are deliberately separate classes and maps:

- read-only Inspector display continues to use `ComponentInspectorRegistry`;
- writeback code must opt into `ComponentEditorRegistry`;
- unregistered type hash, invalid entity, and valid entity-without-component keep
  the same explicit error/empty-view semantics as the read-only contract.

The mutable registry does not own write policy. Editor panels still write through
reflection (`PropertyInfo::SetRawValue`) and higher-level scene APIs such as
`SceneWorld::MarkTransformDirty`.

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
