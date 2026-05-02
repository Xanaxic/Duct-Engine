# Scene v0 Minimum Core Implementation Plan

> Reviewed and revised: 2026-05-02
>
> This plan is intended for a secondary coding model. Follow it task-by-task,
> keep diffs minimal, and verify each task before moving on. Do not paste code
> from older plan revisions without checking it against the current repository
> APIs.

## Review Verdict

The direction is correct: Scene v0 should be a pure ECS-backed L5 module that
adds transform hierarchy, name/tag lookup, and a minimal scene binary
save/load layer without depending on rendering/platform/application.

The previous plan was not safe to execute as-is. The main blockers were:

- It used `doctest`, while current unit tests in this repo are standalone
  `assert`-based executables with `int main()`.
- It gave an invalid include-boundary rule tuple for
  `tools/check_include_boundaries.py`; current rules require
  `(scope_glob, forbidden_patterns, description)`.
- It missed several real API details in `duct::ecs::World`, `Result<T>`,
  `System`, and the binary reader/writer implementation.
- It allowed hierarchy cycles as a caller responsibility, conflicting with
  `docs/architecture/02-systems/05-scene-world.md`, which requires defensive
  cycle handling.
- It did not clearly define facade ownership rules, tag-index rebuild behavior,
  load preconditions, duplicate-tag failure handling, or partial-load behavior.
- It serialized only part of the scene but described it as generic component
  serialization. This revision makes the v0 file format explicit.

After the revisions below, the plan is executable.

## Required Reading

Read these before coding:

1. `.github/copilot-instructions.md`
2. `docs/engineering/agent-coding-guidelines.md`
3. `docs/engineering/project-coding-overrides.md`
4. `docs/architecture/00-overview.md`
5. `docs/architecture/01-core/04-ecs.md`
6. `docs/architecture/01-core/14-serialization.md`
7. `docs/architecture/02-systems/05-scene-world.md`

Current API facts that matter:

- `duct::ecs::EntityHandle` is declared in `engine/core/entity_handle.h`, but
  lives in namespace `duct::ecs`.
- `duct::ecs::World` currently exposes `CreateEntity`, `DestroyEntity`,
  `IsEntityValid`, `AddComponent`, `RemoveComponent`, `GetComponent`,
  `HasComponent`, `ForEach`, `Clear`, and `GetEntityCount`.
- This plan adds a small ECS public query API before Scene systems use it:
  `TryGetComponent`, `HasAllComponents`, and `ForEachEntityWith`.
  During that task, migrate existing internal call sites and remove the old
  `ForEach` API instead of keeping a compatibility alias.
- `duct::ecs::System` stores protected `world_`; subclasses call
  `duct::ecs::System(world)` in constructors.
- Unit tests use `<cassert>` and a custom `main()`, not doctest.
- `Result<T>::Unwrap()` returns a reference for lvalue results. Do not take the
  address of `result.Unwrap()` when the value may be a temporary expression.
- `BinaryWriter`/`BinaryReader` already support `Float2/3/4`, strings, scalar
  types, and `EntityHandle`; they do not yet support `PropertyType::Quat`.

## Scope

### In Scope

- New static library target: `duct_scene`.
- Pure data components:
  - `duct::scene::Transform`
  - `duct::scene::LocalToWorld`
  - `duct::scene::Parent`
  - `duct::scene::Children`
  - `duct::scene::TransformDirty`
  - `duct::scene::Name`
  - `duct::scene::Tag`
- `Transform` reflection and binary round-trip support.
- `DeducePropertyType<duct::math::float3>()`.
- `DeducePropertyType<duct::math::Quat>()`.
- `BinaryWriter` and `BinaryReader` support for `PropertyType::Quat`.
- ECS public query API foundation in `duct::ecs::World`, without exposing EnTT
  or `entt::registry` to Scene.
- `ComputeWorldTransforms` system with dirty-subtree traversal, cycle guard,
  and max-depth guard.
- `SceneWorld` facade for scene-owned entity creation/destruction,
  parent/child management, name lookup, unique tag lookup, and index rebuild.
- Minimal `.ductscene`-style binary buffer serializer:
  - Transform payload via existing `BinaryWriter`/`BinaryReader`.
  - Parent relation, name, and tag stored as scene metadata.
- Unit tests for each task.
- Include-boundary rule for `engine/scene/**`.

### Out of Scope

- Rendering integration, mesh components, cameras, lights, visibility, culling,
  LOD, octree/spatial queries, streaming sectors, prefabs, editor UI, script
  bindings, physics integration, and multi-scene composition.
- Generic ECS world serialization. Scene v0 serializes only scene-owned entities
  created through `SceneWorld::CreateEntity()` or entities that have
  `duct::scene::Transform`.

## Global Constraints

- Scene must not include or link rendering, platform, application, SDL, or
  Vulkan.
- Scene must not include `<entt/...>` or use `entt::registry` directly. Scene
  goes through `duct_ecs` public APIs only. If a future hot path needs EnTT
  internals, add a deliberately named ECS-owned escape hatch with separate
  review; do not add it in this plan.
- Components stay pure data. All behavior lives in systems/facades/serializer.
- Structural ECS changes during iteration must collect entity handles first,
  then mutate after collection.
- Scene-owned entities are defined as entities with `duct::scene::Transform`.
  This matches current `World` API because there is no generic all-entity
  iterator.
- `SceneWorld` is the supported mutation path for scene hierarchy/tag state.
  Direct `World::DestroyEntity` or direct `Tag` mutation can leave facade
  indexes stale. Add `SceneWorld::RebuildIndices()` for recovery and loading.
- `SceneSerializer::Load` v0 precondition: target `World` must be empty.
  Return `Err(InvalidData, ...)` if not empty. On load failure after entities
  have been created, the caller should discard/clear that world; v0 does not
  promise rollback.
- Empty tag string means remove the tag. Duplicate non-empty tags are errors.
- Empty name string is allowed.
- `Children` and `LocalToWorld` are runtime/cache components and are not
  serialized directly. They are rebuilt after load.
- Scene v0 code should prefer the new ECS public query helpers:
  - use `ForEachEntityWith<T...>` for iteration;
  - use `TryGetComponent<T>` for optional component reads/writes;
  - use `HasAllComponents<T...>` when checking a required component set;
  - keep `GetComponent<T>` for required access where missing is an error.

## Task 1: Extend Reflection/Binary Serialization for Scene Math

### Files

- Modify `engine/serialization/reflection_registry.h`
- Modify `engine/serialization/binary_writer.cpp`
- Modify `engine/serialization/binary_reader.cpp`
- Modify `tests/unit/serialization/test_reflection_macros.cpp`
- Prefer adding coverage to `tests/unit/serialization/test_binary_reader.cpp`
  or `test_binary_writer.cpp` if a more focused round-trip test already fits
  their patterns.

### Implementation

1. Add math includes to `reflection_registry.h` near existing includes:
   - `engine/core/math/vec3.h`
   - `engine/core/math/quat.h`
2. In namespace `duct::serial`, add `DeducePropertyType` specializations:
   - `duct::math::float3` -> `duct::core::PropertyType::Float3`
   - `duct::math::Quat` -> `duct::core::PropertyType::Quat`
3. Add `PropertyType::Quat` handling in `BinaryWriter::WritePropertyValue`:
   write four floats as little-endian `u32` bit patterns, exactly like
   `Float4`.
4. Add `PropertyType::Quat` handling in `BinaryReader::ReadPropertyValue`:
   read four `u32` values, store each in a local `std::uint32_t bits`, then
   `std::memcpy(&f[i], &bits, sizeof(float))`.
5. Tests must use `assert`, not doctest. Extend
   `TestDeducePropertyType()` in `test_reflection_macros.cpp` to check
   `float3` and `Quat`.
6. Add or extend a binary serialization round-trip test that reflects a local
   struct containing a `duct::math::Quat` and verifies x/y/z/w survive.

### Verification

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_serialization
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_reflection_macros
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R "duct_test_reflection_macros|duct_test_binary"
```

## Task 2: Create `duct_scene` Target and Test Directory

### Files

- Create `engine/scene/CMakeLists.txt`
- Create `engine/scene/scene.cpp`
- Modify `engine/CMakeLists.txt`
- Create `tests/unit/scene/CMakeLists.txt`
- Modify `tests/unit/CMakeLists.txt`

### Implementation

1. Add `add_subdirectory(scene)` to `engine/CMakeLists.txt` after
   serialization.
2. Add `add_subdirectory(scene)` to `tests/unit/CMakeLists.txt` after
   serialization.
3. `engine/scene/CMakeLists.txt` creates static library `duct_scene` with
   `scene.cpp` initially.
4. `duct_scene` public include directory is `${PROJECT_SOURCE_DIR}`.
5. `duct_scene` links public:
   - `duct_ecs`
   - `duct_serialization`
6. Match compile features, compile definitions, platform definitions,
   `duct_set_target_warnings`, and `source_group` style from existing engine
   targets.
7. `tests/unit/scene/CMakeLists.txt` may start as an empty placeholder comment.

### Verification

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_scene
```

## Task 3: Add Scene Components

### Files

- Create `engine/scene/components/transform.h`
- Create `engine/scene/components/transform.cpp`
- Create `engine/scene/components/hierarchy.h`
- Create `engine/scene/components/name_tag.h`
- Modify `engine/scene/CMakeLists.txt`
- Create `tests/unit/scene/test_scene_components.cpp`
- Modify `tests/unit/scene/CMakeLists.txt`

### Component Contracts

`Transform`:

- Namespace `duct::scene`.
- Fields:
  - `duct::math::float3 position{}`
  - `duct::math::Quat rotation = duct::math::Quat::Identity()`
  - `duct::math::float3 scale{1.0F, 1.0F, 1.0F}`
- Has `DUCT_REFLECT()`.
- Reflection properties: `position`, `rotation`, `scale`.

`LocalToWorld`:

- Field: `duct::math::float4x4 matrix = duct::math::float4x4::Identity()`.
- No reflection in v0.

`Parent`:

- Field: `duct::ecs::EntityHandle entity = duct::ecs::EntityHandle::Null()`.
- No reflection required for v0 scene file; parent is serialized as a scene
  metadata parent index.

`Children`:

- Field: `std::vector<duct::ecs::EntityHandle> entities{}`.
- Runtime only.

`TransformDirty`:

- Empty tag component.

`Name`:

- Field: `std::string value{}`.

`Tag`:

- Field: `std::string value{}`.
- Uniqueness is enforced by `SceneWorld`, not by the component itself.

### Tests

Use one assert-based executable `duct_test_scene_components`.

Test:

- `Transform` defaults.
- `LocalToWorld` identity defaults.
- `Parent` default null.
- `Children` default empty.
- `Name` and `Tag` default empty.
- `Transform` reflection registration succeeds and reports `Float3`, `Quat`,
  `Float3` properties.
- `Transform` binary round-trip through `BinaryWriter`/`BinaryReader`,
  including rotation x/y/z/w.

### Verification

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_scene_components
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R duct_test_scene_components
```

## Task 4: Add ECS Public Query API Foundation

### Files

- Modify `engine/ecs/world.h`
- Modify `tests/unit/ecs/test_world.cpp`
- Modify `tests/unit/ecs/test_system.cpp`
- Modify `docs/architecture/01-core/04-ecs.md`

### Purpose

This task prevents Scene from drifting toward direct EnTT usage. `duct_ecs`
remains the owner of EnTT; Scene and later systems use a small, stable public
query surface.

Do not expose `entt::registry`, `entt::view`, or `entt::entity` in public
headers for this task.

### API Contract

Add these public `duct::ecs::World` methods:

```cpp
template <typename T>
[[nodiscard]] auto TryGetComponent(EntityHandle entity) noexcept -> T*;

template <typename T>
[[nodiscard]] auto TryGetComponent(EntityHandle entity) const noexcept -> const T*;

template <typename... T>
[[nodiscard]] auto HasAllComponents(EntityHandle entity) const noexcept -> bool;

template <typename... Component, typename Fn>
void ForEachEntityWith(Fn&& func);

template <typename... Component, typename Fn>
void ForEachEntityWith(Fn&& func) const;
```

Remove the existing `ForEach` overloads in the same task. This is an intentional
early API cleanup: new and existing engine code must use `ForEachEntityWith`.

### Semantics

- `TryGetComponent<T>` returns `nullptr` for null, invalid, or missing
  component. It does not allocate and does not return `Result` because this is
  for optional/fast-path reads.
- `HasAllComponents<T...>` returns false for null/invalid handles.
- `ForEachEntityWith<T...>` callback receives `EntityHandle` first, then
  component references.
- Const `ForEachEntityWith<const T...>` must pass const component references.
- Do not change entity handle conversion semantics.
- Do not add direct registry accessors.
- Remove old `ForEach` declarations and template implementations from
  `engine/ecs/world.h`.
- Migrate all current `World::ForEach` call sites in the repository to
  `World::ForEachEntityWith`.
- Update the ECS architecture doc API section to mention these helpers as the
  intended public query surface for higher layers.

### Tests

Extend `tests/unit/ecs/test_world.cpp` with assert-based tests:

- `TryGetComponent` returns pointer for present component and nullptr for
  missing/null/destroyed entities.
- Const `TryGetComponent` returns const pointer.
- `HasAllComponents<A, B>` is true only when all components are present.
- `ForEachEntityWith<A, B>` iterates the expected matching entities.
- `test_world.cpp` no longer references `ForEach`.
- `test_system.cpp` uses `world_.ForEachEntityWith`.

### Verification

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_world
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_system
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R "duct_test_world|duct_test_system"
```

## Task 5: Implement `ComputeWorldTransforms`

### Files

- Create `engine/scene/systems/compute_world_transforms.h`
- Create `engine/scene/systems/compute_world_transforms.cpp`
- Modify `engine/scene/CMakeLists.txt`
- Create `tests/unit/scene/test_compute_world_transforms.cpp`
- Modify `tests/unit/scene/CMakeLists.txt`

### API Contract

```cpp
namespace duct::scene {

class ComputeWorldTransforms final : public duct::ecs::System {
public:
    explicit ComputeWorldTransforms(duct::ecs::World& world);
    void OnUpdate() override;

    static constexpr int kMaxHierarchyDepth = 256;
};

} // namespace duct::scene
```

Private helpers are allowed. Keep them in the `.cpp` unless tests require
public access.

### Algorithm

1. Collect all entities with `TransformDirty` into a vector.
2. For each dirty entity, determine the update root:
   - climb parent links while the parent is valid and also has
     `TransformDirty`;
   - stop at the first clean/invalid/root parent;
   - detect cycles while climbing and log/skip the branch if found.
3. Deduplicate update roots.
4. For each update root, recursively compute:
   - local matrix = `duct::math::float4x4::TRS(position, rotation, scale)`;
   - world matrix = parent world matrix * local matrix;
   - if no parent, world matrix = local matrix;
   - add `LocalToWorld` if missing, otherwise assign it;
   - recurse direct children even if they are not dirty, because a dirty parent
     affects the subtree;
   - remove `TransformDirty` from updated entities if present.
5. Maintain a recursion path set to detect cycles. On cycle, log an error with
   `DUCT_LOG_ERROR` and stop that branch.
6. Enforce `kMaxHierarchyDepth`. If exceeded, log an error/warn and stop that
   branch. Do not assert-only; release builds must also avoid infinite
   recursion.

### Edge Cases

- Parent handle is null: entity is root.
- Parent handle is invalid/missing `LocalToWorld`: treat entity as root for
  this update and log a warning/error.
- Entity has no `Transform`: skip it and clear dirty if present.
- Entity has `Children` entries that are stale/invalid: skip stale children.
- Removing `TransformDirty` while iterating is forbidden. Collect first, mutate
  later/inside recursion after collection.

### Tests

Use assert-based executable `duct_test_scene_compute_world_transforms`.

Test:

- Single root computes translation into `LocalToWorld`.
- Parent + child world matrix includes parent and child translation.
- Three-level hierarchy works.
- Dirty parent updates clean child subtree.
- Dirty child under clean parent uses parent world matrix.
- Dirty tags are removed after update.
- Cycle in `Children` does not hang. Construct the cycle manually if
  `SceneWorld` later prevents it.
- Depth > 256 does not hang.

### Verification

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_scene_compute_world_transforms
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R duct_test_scene_compute_world_transforms
```

## Task 6: Implement `SceneWorld` Facade

### Files

- Create `engine/scene/scene_world.h`
- Create `engine/scene/scene_world.cpp`
- Modify `engine/scene/CMakeLists.txt`
- Create `tests/unit/scene/test_scene_world.cpp`
- Modify `tests/unit/scene/CMakeLists.txt`

### API Contract

Use this public shape unless implementation discovers a compile blocker:

```cpp
namespace duct::scene {

class SceneWorld {
public:
    explicit SceneWorld(duct::ecs::World& world);

    [[nodiscard]] auto GetWorld() noexcept -> duct::ecs::World&;
    [[nodiscard]] auto GetWorld() const noexcept -> const duct::ecs::World&;

    [[nodiscard]] auto CreateEntity() -> duct::ecs::EntityHandle;
    [[nodiscard]] auto DestroyEntity(duct::ecs::EntityHandle entity) -> duct::Result<void>;

    [[nodiscard]] auto SetParent(duct::ecs::EntityHandle child,
                                 duct::ecs::EntityHandle parent) -> duct::Result<void>;
    [[nodiscard]] auto ClearParent(duct::ecs::EntityHandle child) -> duct::Result<void>;
    [[nodiscard]] auto GetParent(duct::ecs::EntityHandle entity) const
        -> std::optional<duct::ecs::EntityHandle>;
    [[nodiscard]] auto GetChildren(duct::ecs::EntityHandle entity) const
        -> std::vector<duct::ecs::EntityHandle>;

    [[nodiscard]] auto SetName(duct::ecs::EntityHandle entity, std::string name)
        -> duct::Result<void>;
    [[nodiscard]] auto GetName(duct::ecs::EntityHandle entity) const -> std::string;
    [[nodiscard]] auto FindByName(std::string_view name) const
        -> std::vector<duct::ecs::EntityHandle>;

    [[nodiscard]] auto SetTag(duct::ecs::EntityHandle entity, std::string tag)
        -> duct::Result<void>;
    [[nodiscard]] auto RemoveTag(duct::ecs::EntityHandle entity) -> duct::Result<void>;
    [[nodiscard]] auto FindByTag(std::string_view tag) const
        -> std::optional<duct::ecs::EntityHandle>;

    [[nodiscard]] auto RebuildIndices() -> duct::Result<void>;
    [[nodiscard]] auto GetSceneEntityCount() const -> std::size_t;

private:
    duct::ecs::World* world_ = nullptr;
    std::unordered_map<std::string, duct::ecs::EntityHandle> tagIndex_;
};

} // namespace duct::scene
```

### Behavior Contract

- `CreateEntity()` creates a `World` entity and adds:
  - `Transform`
  - `LocalToWorld`
  - `TransformDirty`
- `DestroyEntity(entity)`:
  - validates entity;
  - recursively destroys descendants;
  - removes the entity from its parent's `Children`;
  - removes all affected tags from `tagIndex_`;
  - avoids infinite recursion with a visited set.
- `SetParent(child, parent)`:
  - validates child;
  - `parent == EntityHandle::Null()` delegates to `ClearParent`;
  - validates parent when non-null;
  - rejects self-parent;
  - rejects cycles by walking ancestors from `parent` toward root;
  - removes child from old parent's `Children`;
  - sets/replaces `Parent` on child;
  - adds `Children` to parent if missing;
  - appends child only if not already present;
  - marks child `TransformDirty` if missing.
- `ClearParent(child)` removes parent relation and old parent child-list entry.
- `GetChildren(entity)` returns a copy and filters out stale invalid handles.
- `SetName` adds or updates `Name`.
- `FindByName` is O(n), scans `Name` components, and may return multiple
  entities.
- `SetTag(entity, "")` removes the tag.
- `SetTag(entity, tag)` rejects duplicates held by a different valid entity.
- `FindByTag` is O(1) through `tagIndex_`.
- `RebuildIndices()` scans `Tag` components, clears `tagIndex_`, and returns
  `Err(AlreadyExists, ...)` on duplicate non-empty tags.
- All facade methods return explicit `Result` for failures; do not silently
  ignore failed `World` component operations.

### Tests

Use assert-based executable `duct_test_scene_world`.

Test:

- `CreateEntity` adds expected components.
- Parent/child set, clear, and reparent update both `Parent` and `Children`.
- Self-parent and ancestor cycle are rejected.
- Destroy parent cascades children and removes tags.
- Destroy child removes it from parent children.
- Names can duplicate and `FindByName` returns all matches.
- Unique tag lookup works.
- Duplicate tag returns `ErrorCode::AlreadyExists`.
- Empty tag removes tag.
- `RebuildIndices` detects duplicate tags if components were manually mutated.
- Invalid/null handles return explicit errors.

### Verification

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_scene_world
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R duct_test_scene_world
```

## Task 7: Implement Scene Binary Save/Load

### Files

- Create `engine/scene/scene_serializer.h`
- Create `engine/scene/scene_serializer.cpp`
- Modify `engine/scene/CMakeLists.txt`
- Create `tests/unit/scene/test_scene_serializer.cpp`
- Modify `tests/unit/scene/CMakeLists.txt`

### API Contract

```cpp
namespace duct::scene {

class SceneSerializer {
public:
    explicit SceneSerializer(duct::core::TypeRegistry& registry);

    [[nodiscard]] auto Save(const SceneWorld& sceneWorld) const
        -> duct::Result<std::vector<std::byte>>;
    [[nodiscard]] auto Load(SceneWorld& sceneWorld, std::span<const std::byte> data) const
        -> duct::Result<void>;

private:
    duct::core::TypeRegistry* registry_ = nullptr;
};

} // namespace duct::scene
```

### File Format v0

All integers are little-endian.

```text
[SceneHeader]
  u32 magic              // choose a constant, e.g. "SCN0" little-endian
  u32 version            // 1
  u32 entityCount
  u32 transformSectionSize

[TransformSection]
  bytes from BinaryWriter containing exactly entityCount Transform objects

[MetadataSection repeated entityCount times]
  u8 flags
     bit 0: hasParent
     bit 1: hasName
     bit 2: hasTag
  if hasParent: u32 parentIndex
  if hasName:   u32 utf8ByteLength + bytes
  if hasTag:    u32 utf8ByteLength + bytes
```

Parent indices refer to the saved transform entity order. Do not write raw
`EntityHandle` values for parent relationships because runtime handles are not
portable across loads.

### Save Contract

1. Register `Transform` reflection with the provided `TypeRegistry`
   idempotently.
2. Collect all entities with `Transform` in a single `World::ForEachEntityWith<Transform>`
   pass:
   - entity handle order;
   - transform component;
   - optional parent handle;
   - optional name;
   - optional tag;
   - map entity handle -> saved index.
3. If a non-null parent points to an entity not in the saved set, return
   `Err(InvalidData, ...)`. Do not write a sentinel for a broken parent.
4. Serialize exactly one `Transform` object per saved entity using
   `BinaryWriter`.
5. Write metadata after the transform section.
6. Reject counts/sizes that exceed `std::uint32_t` max.
7. Save empty scenes successfully.

### Load Contract

1. Require target `sceneWorld.GetWorld().GetEntityCount() == 0`.
2. Validate minimum header size, magic, version, section bounds, and metadata
   bounds before reading past any data.
3. Register `Transform` reflection idempotently.
4. Begin `BinaryReader` on transform section and require
   `reader.GetObjectCount() == entityCount`.
5. Create `entityCount` scene entities through `SceneWorld::CreateEntity()`.
6. Read one `Transform` object per entity and assign it to the created
   entity's existing `Transform`.
7. Validate checksum on the transform section.
8. Parse metadata:
   - parent index must be `< entityCount`; otherwise return `Err(InvalidData)`;
   - check every `SetParent`, `SetName`, and `SetTag` result;
   - duplicate tags during load must fail.
9. After metadata, require `metaOffset == data.size()` so trailing garbage is
   rejected.
10. Call `sceneWorld.RebuildIndices()` before returning success.

### Tests

Use assert-based executable `duct_test_scene_serializer`.

Test:

- Save/load empty scene.
- Save/load one named entity and verify transform values.
- Save/load parent-child-grandchild hierarchy and verify restored parent.
- Save/load duplicate names.
- Save/load tag and O(1) lookup after load.
- Bad magic returns error.
- Newer version returns `SchemaVersionMismatch`.
- Truncated header, truncated transform section, and truncated metadata return
  errors.
- Parent index out of range returns error.
- Duplicate tag metadata returns error. This may be built by mutating saved
  bytes or by constructing a manual minimal scene buffer.
- Loading into non-empty world returns error.

### Verification

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_scene_serializer
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R duct_test_scene_serializer
```

## Task 8: Include Boundary Rule

### Files

- Modify `tools/check_include_boundaries.py`

### Implementation

Add this rule to `RULES` near ECS/serialization rules:

```python
(
    "engine/scene/**",
    [
        r'"engine/rendering/',
        r'"engine/platform/',
        r'"engine/application/',
        r"<vulkan/",
        r'"vulkan/',
        r"<SDL3/",
        r'"SDL3/',
        r"<SDL_",
        r'"SDL_',
        r"<entt/",
        r'"entt/',
        r"<EnTT/",
        r'"EnTT/',
    ],
    "engine/scene must not include rendering, platform, application, SDL, Vulkan, or EnTT headers",
),
```

Do not forbid `engine/ecs/`, `engine/serialization/`, or `engine/core/` for
Scene.

### Verification

```powershell
python tools\check_include_boundaries.py --root .
```

## Task 9: Final Verification

Run the normal project baseline:

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure
python tools\check_include_boundaries.py --root .
```

If any command cannot be run, record the exact reason and the last successful
verification command.

## Detailed Code Skeletons

This section intentionally keeps code detail in the plan, but treats snippets as
implementation skeletons. The secondary model must still compile against the
current repository and adjust exact includes/formatting if local files have
changed.

### `engine/scene/CMakeLists.txt`

Start with this in Task 2, then append new files as later tasks create them:

```cmake
add_library(duct_scene STATIC
    scene.cpp
)

target_include_directories(duct_scene PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_link_libraries(duct_scene PUBLIC
    duct_ecs
    duct_serialization
)

target_compile_features(duct_scene PUBLIC cxx_std_20)

target_compile_definitions(duct_scene PUBLIC
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

if(WIN32)
    target_compile_definitions(duct_scene PUBLIC DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_scene PUBLIC DUCT_PLATFORM_LINUX)
endif()

duct_set_target_warnings(duct_scene)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    scene.cpp
)
```

By the end of Task 7 the source list should include:

```cmake
    components/transform.h
    components/transform.cpp
    components/hierarchy.h
    components/name_tag.h
    systems/compute_world_transforms.h
    systems/compute_world_transforms.cpp
    scene_world.h
    scene_world.cpp
    scene_serializer.h
    scene_serializer.cpp
```

### Component Files

`engine/scene/components/transform.h`:

```cpp
#pragma once

#include "engine/core/math/mat4.h"
#include "engine/core/math/quat.h"
#include "engine/core/math/vec3.h"
#include "engine/serialization/reflection_macros.h"

namespace duct::scene {

struct Transform {
    duct::math::float3 position{};
    duct::math::Quat rotation = duct::math::Quat::Identity();
    duct::math::float3 scale{1.0F, 1.0F, 1.0F};

    DUCT_REFLECT()
};

struct LocalToWorld {
    duct::math::float4x4 matrix = duct::math::float4x4::Identity();
};

} // namespace duct::scene
```

`engine/scene/components/transform.cpp`:

```cpp
#include "transform.h"

DUCT_REFLECT_BEGIN(duct::scene::Transform)
    DUCT_PROPERTY(position, "Position")
    DUCT_PROPERTY(rotation, "Rotation")
    DUCT_PROPERTY(scale, "Scale")
DUCT_REFLECT_END()
```

`engine/scene/components/hierarchy.h`:

```cpp
#pragma once

#include "engine/core/entity_handle.h"

#include <vector>

namespace duct::scene {

struct Parent {
    duct::ecs::EntityHandle entity = duct::ecs::EntityHandle::Null();
};

struct Children {
    std::vector<duct::ecs::EntityHandle> entities{};
};

struct TransformDirty {};

} // namespace duct::scene
```

`engine/scene/components/name_tag.h`:

```cpp
#pragma once

#include <string>

namespace duct::scene {

struct Name {
    std::string value{};
};

struct Tag {
    std::string value{};
};

} // namespace duct::scene
```

### Serialization Task Snippets

Add these includes to `engine/serialization/reflection_registry.h`:

```cpp
#include "engine/core/math/quat.h"
#include "engine/core/math/vec3.h"
```

Add specializations after `EntityHandle`:

```cpp
template <> constexpr auto DeducePropertyType<duct::math::float3>() -> duct::core::PropertyType {
    return duct::core::PropertyType::Float3;
}

template <> constexpr auto DeducePropertyType<duct::math::Quat>() -> duct::core::PropertyType {
    return duct::core::PropertyType::Quat;
}
```

Add `Quat` writer support near the existing `Float2/3/4` case. Either fold it
into the existing float-vector case as count 4, or add this separate case:

```cpp
case duct::core::PropertyType::Quat: {
    auto* f = static_cast<const float*>(data);
    for (int i = 0; i < 4; ++i) {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &f[i], sizeof(float));
        WriteU32(bits);
    }
    break;
}
```

Add matching reader support:

```cpp
case duct::core::PropertyType::Quat: {
    auto* f = static_cast<float*>(buffer);
    for (int i = 0; i < 4; ++i) {
        auto res = ReadU32(offset);
        if (res.IsErr()) return AsVoidErr(res);
        auto bits = res.Unwrap();
        std::memcpy(&f[i], &bits, sizeof(float));
    }
    break;
}
```

Do not use `std::memcpy(&f[i], &res.Unwrap(), ...)`; that takes the address of a
value returned through the `Result` API and is easy to get wrong.

### ECS Public Query API Snippets

Add declarations to the public section of `engine/ecs/world.h` near existing
component/query operations:

```cpp
template <typename T>
[[nodiscard]] auto TryGetComponent(EntityHandle entity) noexcept -> T*;

template <typename T>
[[nodiscard]] auto TryGetComponent(EntityHandle entity) const noexcept -> const T*;

template <typename... T>
[[nodiscard]] auto HasAllComponents(EntityHandle entity) const noexcept -> bool;

template <typename... Component, typename Fn>
void ForEachEntityWith(Fn&& func);

template <typename... Component, typename Fn>
void ForEachEntityWith(Fn&& func) const;
```

Template implementation can live in `world.h` alongside the existing
`AddComponent` templates:

```cpp
template <typename T>
auto World::TryGetComponent(EntityHandle entity) noexcept -> T* {
    if (entity.index == 0) {
        return nullptr;
    }
    auto e = detail::ToEnttEntity(entity);
    if (!registry_.valid(e)) {
        return nullptr;
    }
    return registry_.try_get<T>(e);
}

template <typename T>
auto World::TryGetComponent(EntityHandle entity) const noexcept -> const T* {
    if (entity.index == 0) {
        return nullptr;
    }
    auto e = detail::ToEnttEntity(entity);
    if (!registry_.valid(e)) {
        return nullptr;
    }
    return registry_.try_get<T>(e);
}

template <typename... T>
auto World::HasAllComponents(EntityHandle entity) const noexcept -> bool {
    if (entity.index == 0) {
        return false;
    }
    auto e = detail::ToEnttEntity(entity);
    if (!registry_.valid(e)) {
        return false;
    }
    return registry_.all_of<T...>(e);
}

template <typename... Component, typename Fn>
void World::ForEachEntityWith(Fn&& func) {
    auto view = registry_.view<Component...>();
    view.each([&func](entt::entity e, Component&... comps) {
        func(detail::FromEnttEntity(e), comps...);
    });
}

template <typename... Component, typename Fn>
void World::ForEachEntityWith(Fn&& func) const {
    auto view = registry_.view<Component...>();
    view.each([&func](entt::entity e, const Component&... comps) {
        func(detail::FromEnttEntity(e), comps...);
    });
}
```

Delete the old `ForEach` declarations and implementations from `world.h`, then
migrate existing call sites:

```cpp
// Before
world_.ForEach<Position, const Velocity>(...);

// After
world_.ForEachEntityWith<Position, const Velocity>(...);
```

This keeps EnTT in `duct_ecs`, gives downstream modules a clearer query
contract, and avoids carrying a vague compatibility alias in the early API.

### `ComputeWorldTransforms` Structure

`compute_world_transforms.h` should stay small:

```cpp
#pragma once

#include "engine/ecs/system.h"

namespace duct::scene {

class ComputeWorldTransforms final : public duct::ecs::System {
public:
    explicit ComputeWorldTransforms(duct::ecs::World& world);
    void OnUpdate() override;

    static constexpr int kMaxHierarchyDepth = 256;
};

} // namespace duct::scene
```

Recommended `.cpp` structure:

```cpp
#include "compute_world_transforms.h"

#include "engine/core/log/log.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"

#include <algorithm>
#include <string>
#include <unordered_set>
#include <vector>

namespace duct::scene {
namespace {

constexpr duct::log::Category kSceneLog{"Scene"};

[[nodiscard]] auto HasHandle(const std::vector<duct::ecs::EntityHandle>& handles,
                             duct::ecs::EntityHandle entity) -> bool {
    return std::find(handles.begin(), handles.end(), entity) != handles.end();
}

} // namespace

ComputeWorldTransforms::ComputeWorldTransforms(duct::ecs::World& world)
    : duct::ecs::System(world) {}

void ComputeWorldTransforms::OnUpdate() {
    std::vector<duct::ecs::EntityHandle> dirtyEntities;
    world_.ForEachEntityWith<TransformDirty>([&](duct::ecs::EntityHandle entity, TransformDirty&) {
        dirtyEntities.push_back(entity);
    });

    std::vector<duct::ecs::EntityHandle> roots;
    for (auto entity : dirtyEntities) {
        // Climb to the topmost dirty ancestor. Keep a path set/vector here to
        // detect cycles. Add only unique roots to roots.
    }

    for (auto root : roots) {
        // Recursively compute using Identity parent matrix and an empty path.
    }
}

} // namespace duct::scene
```

When implementing recursion, prefer a private free function in the `.cpp`:

```cpp
void UpdateRecursive(duct::ecs::World& world,
                     duct::ecs::EntityHandle entity,
                     const duct::math::float4x4& parentWorld,
                     int depth,
                     std::vector<duct::ecs::EntityHandle>& path);
```

Inside it:

- Return early if `depth > ComputeWorldTransforms::kMaxHierarchyDepth`.
- Return early and log if `entity` already exists in `path`.
- Get `Transform`; if missing, remove dirty if present and return.
- Compute `local = duct::math::float4x4::TRS(...)`.
- Write or add `LocalToWorld`.
- Copy `Children.entities` before recursing so stale or modified lists do not
  invalidate iteration assumptions.
- Remove `TransformDirty` only after the entity has been processed.

### `SceneWorld` Implementation Notes

Use these helper patterns in `scene_world.cpp`:

```cpp
namespace {

auto EnsureDirty(duct::ecs::World& world, duct::ecs::EntityHandle entity) -> duct::Result<void> {
    if (world.HasComponent<TransformDirty>(entity)) {
        return duct::Result<void>::Ok();
    }
    auto result = world.AddComponent<TransformDirty>(entity);
    if (result.IsErr()) {
        return duct::Result<void>::Err(result.GetError(), std::string(result.GetMessage()));
    }
    return duct::Result<void>::Ok();
}

void RemoveChildReference(Children& children, duct::ecs::EntityHandle child) {
    children.entities.erase(
        std::remove(children.entities.begin(), children.entities.end(), child),
        children.entities.end());
}

} // namespace
```

Constructor and basic accessors:

```cpp
SceneWorld::SceneWorld(duct::ecs::World& world) : world_(&world) {}

auto SceneWorld::GetWorld() noexcept -> duct::ecs::World& {
    return *world_;
}

auto SceneWorld::GetWorld() const noexcept -> const duct::ecs::World& {
    return *world_;
}
```

`CreateEntity()` shape:

```cpp
auto SceneWorld::CreateEntity() -> duct::ecs::EntityHandle {
    auto entity = world_->CreateEntity();
    (void)world_->AddComponent<Transform>(entity);
    (void)world_->AddComponent<LocalToWorld>(entity);
    (void)world_->AddComponent<TransformDirty>(entity);
    return entity;
}
```

For `SetParent`, the required order is:

1. Validate `child`.
2. Treat null parent as `ClearParent(child)`.
3. Validate parent and reject `child == parent`.
4. Walk parent ancestors to reject cycles.
5. Remove child from previous parent's `Children`.
6. Add or update `Parent` on child.
7. Add or update `Children` on new parent.
8. Mark child dirty.

For `DestroyEntity`, collect descendants first, then destroy deepest first:

```cpp
void CollectSubtree(duct::ecs::World& world,
                    duct::ecs::EntityHandle root,
                    std::vector<duct::ecs::EntityHandle>& out,
                    std::vector<duct::ecs::EntityHandle>& path);
```

Then remove tags from `tagIndex_` before calling `World::DestroyEntity` for
each handle. This prevents stale tag lookup after cascade deletion.

### `SceneSerializer` Helper Snippets

Use local little-endian helpers in `scene_serializer.cpp` rather than depending
on private `BinaryReader` helpers:

```cpp
namespace {

constexpr std::uint32_t kSceneMagic = 0x304E4353; // "SCN0" little-endian
constexpr std::uint32_t kSceneVersion = 1;

void AppendU32(std::vector<std::byte>& data, std::uint32_t value) {
    data.push_back(static_cast<std::byte>(value & 0xFF));
    data.push_back(static_cast<std::byte>((value >> 8) & 0xFF));
    data.push_back(static_cast<std::byte>((value >> 16) & 0xFF));
    data.push_back(static_cast<std::byte>((value >> 24) & 0xFF));
}

auto ReadU32(std::span<const std::byte> data, std::size_t& offset)
    -> duct::Result<std::uint32_t> {
    if (offset + sizeof(std::uint32_t) > data.size()) {
        return duct::Result<std::uint32_t>::Err(
            duct::ErrorCode::InvalidData, "Scene data ended while reading u32");
    }
    std::uint32_t value = static_cast<std::uint32_t>(data[offset]) |
                          (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
                          (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
                          (static_cast<std::uint32_t>(data[offset + 3]) << 24);
    offset += sizeof(std::uint32_t);
    return duct::Result<std::uint32_t>::Ok(value);
}

auto ReadString(std::span<const std::byte> data, std::size_t& offset)
    -> duct::Result<std::string> {
    auto lengthResult = ReadU32(data, offset);
    if (lengthResult.IsErr()) {
        return duct::Result<std::string>::Err(
            lengthResult.GetError(), std::string(lengthResult.GetMessage()));
    }
    auto length = lengthResult.Unwrap();
    if (offset + length > data.size()) {
        return duct::Result<std::string>::Err(
            duct::ErrorCode::InvalidData, "Scene string extends beyond data");
    }
    std::string value(reinterpret_cast<const char*>(data.data() + offset), length);
    offset += length;
    return duct::Result<std::string>::Ok(std::move(value));
}

} // namespace
```

Save record shape:

```cpp
struct EntitySaveRecord {
    duct::ecs::EntityHandle entity{};
    duct::ecs::EntityHandle parent{};
    std::string name{};
    std::string tag{};
    bool hasParent = false;
    bool hasName = false;
    bool hasTag = false;
};
```

Important: collect records in the same order used to write transform objects.
Use that same order for metadata. Parent lookup must use the final
`entity -> index` map.

Load shape:

```cpp
if (sceneWorld.GetWorld().GetEntityCount() != 0) {
    return duct::Result<void>::Err(
        duct::ErrorCode::InvalidData, "Scene load requires an empty world");
}
```

After reading transforms:

```cpp
auto transformResult = sceneWorld.GetWorld().GetComponent<Transform>(entity);
if (transformResult.IsErr()) {
    return duct::Result<void>::Err(
        transformResult.GetError(), std::string(transformResult.GetMessage()));
}
transformResult.Unwrap().get() = loadedTransform;
```

Do not ignore `SetParent`, `SetName`, or `SetTag` results during load. Return
their error upward with context.

### Test CMake Pattern

Use this pattern for each scene test executable:

```cmake
add_executable(duct_test_scene_components
    test_scene_components.cpp
)

target_link_libraries(duct_test_scene_components PRIVATE
    duct_scene
)

duct_set_target_warnings(duct_test_scene_components)

add_test(NAME duct_test_scene_components COMMAND duct_test_scene_components)
set_tests_properties(duct_test_scene_components PROPERTIES LABELS unit)
```

Repeat for:

- `duct_test_scene_compute_world_transforms`
- `duct_test_scene_world`
- `duct_test_scene_serializer`

### Assert-Based Test Skeleton

Scene tests should look like existing ECS/serialization tests:

```cpp
#include "engine/scene/scene_world.h"

#include <cassert>

using namespace duct;

static void TestCreateEntityAddsSceneComponents() {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto entity = sceneWorld.CreateEntity();
    assert(world.IsEntityValid(entity));
    assert(world.HasComponent<scene::Transform>(entity));
    assert(world.HasComponent<scene::LocalToWorld>(entity));
    assert(world.HasComponent<scene::TransformDirty>(entity));
}

int main() {
    TestCreateEntityAddsSceneComponents();
    return 0;
}
```

## Milestone Checklist

- [ ] `duct_scene` target builds.
- [ ] `duct_test_world` and `duct_test_system` pass after migrating off
      `World::ForEach`.
- [ ] Serialization supports `float3` reflection and `Quat` reflection/binary
      round-trip.
- [ ] `duct_test_scene_components` passes.
- [ ] `duct_test_scene_compute_world_transforms` passes.
- [ ] `duct_test_scene_world` passes.
- [ ] `duct_test_scene_serializer` passes.
- [ ] Existing serialization and ECS tests still pass.
- [ ] Full CTest baseline passes.
- [ ] Include-boundary checker passes.
- [ ] `engine/scene/**` has no rendering/platform/application/SDL/Vulkan
      dependency.

## Suggested Commit Slices

Use one commit per completed task group:

1. `feat(serialization): add scene math property support`
2. `feat(scene): add scene target and components`
3. `feat(ecs): add public query helpers`
4. `feat(scene): compute world transforms`
5. `feat(scene): add scene world facade`
6. `feat(scene): add binary scene save load`
7. `test(scene): add include boundary coverage`

Keep commits focused. Do not combine unrelated formatting or architecture-doc
rewrites with implementation commits.

## Change Tracking

| Date | Change | Description |
|------|--------|-------------|
| 2026-04-30 | Initial plan | Scene v0 scope defined |
| 2026-05-01 | Review fixes | Added Quat serialization and two-layer scene format |
| 2026-05-02 | Executability review | Rewrote plan against current repo APIs, assert-based tests, boundary checker tuple shape, cycle/depth handling, SceneWorld ownership rules, load/save edge cases, and final DoD |
| 2026-05-02 | ECS query foundation | Added a required ECS public query API task so Scene stays on `duct_ecs` APIs instead of direct EnTT |
