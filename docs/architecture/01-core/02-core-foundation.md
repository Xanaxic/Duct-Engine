---
id: core
layer: 0
title: Core Foundation
status: v0
path: engine/core/
group: core
cmake_targets: [duct_core]
depends_on: []
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: implements
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L0: Core Foundation

## 职责

`duct_core` is the engine's shared foundation target. It provides math, memory primitives, VFS,
logging/profiling/config basics, stable identity values, hash utilities, reflection metadata, and
the `Result<T>`/`ErrorCode` error vocabulary used by higher layers.

本文是 Core Foundation 总入口。Lifetime ownership, identity/handle boundaries, and JobSystem
execution are split into dedicated docs so this file stays readable.

## 依赖

- No module dependency. Core is the root engine library.
- `01-core/error-policy.md` describes the error handling policy implemented by Core.
- `foundation-lifetime.md` describes ownership, borrowed views, shutdown, and GPU retirement language.
- `identity-handles.md` describes persistent ID and runtime handle boundaries.
- `job-system.md` describes the planned worker execution system; it is not currently a `duct_core` API.

## 当前 v0

| Area | Current contract |
|---|---|
| Math | Vectors, matrices, quaternions, geometry, intersections, projection, color, RNG/noise, BVH helpers. |
| Memory | Default, linear, and pool allocator primitives with explicit ownership. Status: v0 (no allocation domain, no leak reporting, `debugName` discarded). Allocation domain taxonomy, leak/OOM contract, and `AllocationDesc` API are **planned for B1** — see `foundation-lifetime.md §Memory Domain & Leak/OOM Contract`. |
| Error | `Result<T>`, `Result<void>`, `ErrorCode`, assert/verify helpers. |
| Identity | `Guid`, `AssetId`, `EntityHandle` value types and stable UUID parsing/formatting. |
| Hash | Stable type hash and CRC helpers. |
| Reflection | `TypeRegistry` for component/resource metadata used by serialization-facing code. |
| I/O | VFS path/mount/read helpers used by resource and tooling paths. 当前 VFS 是 owner-thread v0，无内部同步。 |
| Logging | Basic log API/sinks. |
| Profiler | Tracy-facing wrapper macros/functions; direct Tracy use is not public contract. |
| Config | Engine config and simple CVar support. |

## Not In Core v0

| Topic | Where it belongs |
|---|---|
| Job worker pool and scheduler | `job-system.md` planned module, then ECS scheduler integration. |
| Runtime module registry/lifecycle | `12-application.md` and `foundation-lifetime.md`. |
| GPU memory allocator/budget | `03g-gpu-memory.md`, not Core memory. |
| Resource asset database | `06a-asset-identity-database.md`, tool/editor side. |
| Cook/pack/VFS bundle policy | `06c-cook-pack-pipeline.md` and `06d-runtime-resource-resolution.md`. |
| Scene persistent entity identity | `scene-identity-prefab.md`. |

## Core Rules

1. Core must not depend on Platform, Rendering, ECS, Resource, Scene, Editor, or tools.
2. Public value types should be self-contained and cheap to pass by value or reference.
3. Possible failures return `Result<T>`; silent fallback is not a Core error policy.
4. Stable persistent values (`Guid`, `AssetId`) must have canonical parse/format behavior.
5. Runtime handles are allowed as value types but cannot imply persistent identity.
6. Allocation/lifetime ownership is explicit; borrowed views use `span`, `string_view`, pointers, or references only within owner lifetime.
7. Core wrappers must enforce real invariants or cross-platform/error-policy boundaries; do not wrap standard library calls just for naming.
8. VFS 在 v0 中是单线程归属。除非上层自己提供同步，否则不得假设共享读访问是安全的。

## Public Surface Summary

| Namespace/area | Examples |
|---|---|
| `duct::math` | `float2/3/4`, `mat3/4`, `Quat`, `Transform`, geometry/intersection helpers. |
| `duct::memory` | `Allocator`, `DefaultAllocator`, `LinearAllocator`, `PoolAllocator`. |
| `duct::core` identity | `Guid`, `AssetId`, `AssetIdHash`, entity handle values. |
| `duct::core` error | `Result<T>`, `ErrorCode`, assert/verify utilities. |
| `duct::core` reflection | `TypeRegistry`, type/property metadata. |
| `duct::vfs` | Mount and read helpers for runtime/tool file access. |
| `duct::log` | Category/level/sink basics. |
| `duct::profiler` | Profiling init/shutdown/frame/scope wrapper API. |
| `duct::config` | Engine config and CVar primitives. |

## Split Documents

| Doc | Owns |
|---|---|
| `foundation-lifetime.md` | Ownership terms, service lifetime matrix, shutdown rules, `EngineContext` borrowed rules. |
| `identity-handles.md` | Persistent IDs, runtime handles, cached refs, serialization boundary. |
| `job-system.md` | Planned worker model, counters, `ParallelFor`, shutdown, debug hooks. |
| `threading-model.md` | Cross-subsystem thread ownership matrix and synchronization strategy. |
| `error-policy.md` | Error/result/assert/logging severity policy. |

## Planned Work

- Separate math conventions into a smaller standards doc if math APIs keep expanding.
- Trigger condition met — Add allocator domain policy and leak/OOM reporting: the codebase now uses distinct long-lived, frame, tool, and GPU-adjacent allocation patterns with explicit ownership and shutdown phases. Contract declared in `foundation-lifetime.md §Memory Domain & Leak/OOM Contract`. **Implementation is B1** (not yet implemented; v0 allocators still lack domain tags and `ReportLeaks()`).
- Implement JobSystem as its own explicit module/contract instead of implying it already exists in Core.
- Trigger condition met — Add leak/OOM reporting tied to allocator ownership and shutdown phases. Contract declared in `foundation-lifetime.md §Memory Domain & Leak/OOM Contract`. **Implementation is B1.**

## Memory Contract

> **Status: target / planned for B1.** This section summarizes the memory contract declared in
> B0 (this batch). The full rules live in `foundation-lifetime.md §Memory Domain & Leak/OOM
> Contract`. Nothing here is currently implemented — v0 allocators do not yet carry domain tags,
> leak reporting, or the `AllocationDesc` API.

The v0 memory layer (`DefaultAllocator`, `LinearAllocator`, `PoolAllocator`) is functional but
incomplete. B1 will extend it according to the following contract summary:

- **Domain taxonomy (B1):** Allocations are tagged with a strongly-typed `AllocationDomain`
  enum (`General` / `Frame` / `Resource` / `Tool` / `GpuAdjacent`). Domain is for aggregated
  statistics and leak attribution only — it is not persisted or used as identity.
- **Allocator ownership (B1):** `GetDefaultAllocator()` is a process-scoped singleton owned by
  the runtime entry point. `GetFrameAllocator()` is owned by the game loop and reset each frame.
  Tool-domain allocations do not enter the runtime shutdown contract.
- **Leak reporting (B1):** `DefaultAllocator` gains an explicit `ReportLeaks()` /
  `Shutdown()` method returning `Result<AllocationReport>`. Destructor remains no-fail/no-throw
  (obeys `foundation-lifetime.md §Shutdown 規則` rules 1–2).
- **OOM policy (B1):** Core allocator OOM calls `Fatal` (non-recoverable). This is the fixed
  contract, not a silent fallback.
- **debugName (B1):** `AllocationDesc::debugName` must be backed by a static-lifetime string at
  call sites. No dangling `std::string_view` or `const char*` in allocation records. It is
  runtime-only diagnostic text: do not serialize it, persist it, or treat it as identity (see
  `identity-handles.md §序列化边界`). Intern mechanism deferred to B5.

## 设计决策

| 决策 | 理由 |
|---|---|
| Core is the root layer | Higher modules need common values and error vocabulary without reverse dependencies. |
| Identity lives in Core | Resource, Scene, Save, Editor, and tools need stable UUID values without depending on one another. |
| JobSystem is split out | The old doc described a future fiber scheduler as if it already existed. |
| Lifetime is split out | Ownership/shutdown vocabulary is cross-cutting and should not be buried in math/memory docs. |

## 被依赖

- All engine modules use Core values, math, identity, error, and utility APIs.
- `01-core/error-policy.md`, `foundation-lifetime.md`, and `identity-handles.md` constrain how Core concepts are used.
