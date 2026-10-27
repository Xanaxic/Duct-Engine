---
id: scene-identity-prefab
layer: 5
title: Scene Identity And Prefab Boundary
status: v0
group: runtime
cmake_targets: []
depends_on: [scene, ecs, serialization, resource]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: implements
  versioned-persistent-format: implements
  components-pure-data: implements
---

# Scene Identity And Prefab Boundary

## Responsibility

This document defines the persistent identity contract for scene entities and
the planned boundary for prefab assets, prefab instances, editor-authored
overrides, and save deltas. It closes the boundary between runtime ECS handles
and data that may be stored on disk.

## Current State

Implemented (v0 — scene entity identity foundation):

- `core::SceneEntityId` is a strong-typed 128-bit GUID (`TypedGuid<SceneEntityIdTag>`),
  not convertible to `AssetId`, `ArtifactId`, or a raw `Guid`. A random v4 GUID
  is minted once per entity and persisted; it is never derived from path,
  content, or record order.
- `scene::SceneId` is a pure-data component carrying the entity's
  `SceneEntityId`. `SceneWorld::CreateEntity` mints one automatically;
  `CreateEntityWithId` binds an existing id on load (rejecting null/duplicate).
- `SceneWorld` owns a bidirectional `SceneEntityId <-> EntityHandle` remap
  (`FindBySceneId` / `GetSceneId`) rebuilt by `RebuildIndices` and invalidated on
  `Clear`/unload. This is the Runtime Remap Contract below.
- `ReadEntityNames` validates the current header, identity table and metadata envelope and
  returns stable entity IDs, parent IDs and names without a World, component decoding or resource
  loads. It shares the metadata reader with Load; it does not validate the component record stream.
  ProjectAssets uses this directory for saved Scene / Baked Reflection presentation.
- `Serializer` writes current scene format **v6**: a `SceneEntityId` table
  owns persistent entity identity, parent links are stored by `SceneEntityId`
  rather than record index, and persistable scene-rendering components
  (`Transform`, `MeshRenderer`, `DirectionalLight`, `EnvironmentComponent`)
  are self-describing records. Unknown / schema-mismatch records pass through
  opaquely. The id table is validated (no null, no duplicate) before the world
  is touched. There is no v5 reader.
- Current schema is the only runtime scene serializer contract. The repository
  has no historical record-order scene asset set, so runtime code should not add
  compatibility branches for obsolete layouts.
- Editor startup, Open and saved-reference inspection explicitly use `LoadForEditing`.
  It migrates only `IrradianceVolume` schema 1: the released scalar layout gains axis ratios
  `(1,1,1)`, while the pre-versioned axis-spacing layout retains its stored ratios. The load
  report counts migrated records; Editor marks the document dirty and logs the upgrade.
  Migration is in memory until Save/Save As writes schema 2. Other schema mismatches stay
  opaque; runtime `Load`, the v6 envelope and DIRV v3 are unchanged.

Not yet implemented (still `planned`):

- Prefab asset format, prefab instance id, editor-authored overrides, override
  paths, cross-scene references, and save-delta identity. Names and tags remain
  lookup/editor metadata, not stable persistent identity.

## Persistent Identities

| Identity | Lifetime | Stored where | Notes |
|---|---|---|---|
| `SceneEntityId` | Stable within a scene asset across loads, editor sessions, and saves. | Scene files, prefab overrides, save deltas, cross-entity references. | Implemented 128-bit typed GUID; not a runtime `EntityHandle`. |
| `PrefabAssetId` | Stable project asset identity. | Resource/project asset database and prefab references. | Uses `AssetId` once project asset identity is available. |
| `PrefabInstanceId` | Stable identity of one prefab instance in a scene. | Scene files and save deltas. | Distinguishes multiple instances of the same prefab asset. |
| Runtime `EntityHandle` | Valid only inside one loaded `ecs::World` lifetime. | Runtime remap tables only. | Never serialized as persistent identity. |

## Runtime Remap Contract

Loading a scene builds a per-loaded-scene remap:

```text
SceneEntityId -> EntityHandle
EntityHandle  -> SceneEntityId
```

The remap is owned by Scene, rebuilt on load, and invalidated when the scene is
unloaded or the owning World is cleared. Runtime systems may use
`EntityHandle`; serialization, save, editor references, and prefab overrides
must use persistent IDs.

## Prefab Boundary

| Concept | Contract |
|---|---|
| Prefab asset | Versioned asset containing a root entity tree, component defaults, child `SceneEntityId` values local to the prefab asset, and asset dependencies. |
| Prefab instance | Scene entity or entity subtree with `PrefabAssetId`, `PrefabInstanceId`, and a map from prefab-local entity IDs to scene entity IDs. |
| Variant | Asset-level inheritance of prefab defaults; resolved before instance overrides. |
| Nested prefab | Allowed only when each nested instance has its own `PrefabInstanceId` and remap scope. |
| Runtime entity | Created from prefab data through Scene/ECS; runtime handles are not written back as identity. |

## Override Paths

Overrides address persistent data, not runtime storage addresses:

```text
PrefabInstanceId / SceneEntityId / ComponentTypeId / property.path
```

Rules:

- `ComponentTypeId` must come from the serialization/type registry contract.
- `property.path` is a versioned reflected field path, not a byte offset.
- Array/list overrides need stable element keys or explicit indexed semantics in
  the component schema.
- Removing a component, adding a component, changing a field, and reparenting an
  entity are distinct override operations.
- Override application returns explicit errors for missing entity IDs,
  incompatible component schema versions, or invalid property paths.

## Save And Editor Boundary

- Scene files store scene-authored persistent IDs and prefab instance metadata.
- Prefab files store prefab-local persistent IDs and component defaults.
- Save files store changed `SceneEntityId` or `PrefabInstanceId` data, not
  runtime handles or record indices.
- Editor selection, hierarchy panels, undo/redo, and inspector edits must be
  able to resolve through persistent IDs after reload.
- Runtime-only spawned entities need an explicit persistence policy:
  nonpersistent transient, save-owned dynamic ID, or promoted scene entity.

## Versioning

Scene identity and prefab formats must remain versioned independently from the
scene serializer's current v6 file layout. Future migration paths must handle:

- any future imported historical scene data by generating persistent IDs in an
  explicit editor/import migration step, not by treating record order as stable.
- Prefab asset moves/renames through `AssetId`, not path-derived identity.
- Component field renames through serialization migration metadata.

## Anti-Shortcut Constraints

- Do not use entity name, tag, parent index, record order, array index, runtime
  `EntityHandle`, or VFS path as persistent scene identity.
- Do not serialize parent/child references by runtime handle in public formats.
- Do not let prefab override paths depend on C++ member offsets or container
  iteration order.
- Do not use imported-output or test-only IDs as project-stable scene or prefab
  identity.

## Depended On By

- Scene serialization migrations and future prefab import/load code.
- Save deltas and checkpoint restoration.
- Editor hierarchy, selection, undo/redo, prefab editing, and cross-scene
  reference tools.
