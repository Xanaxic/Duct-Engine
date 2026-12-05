---
id: core
layer: 0
title: Core Foundation
status: v0
path: engine/core/
group: core
cmake_targets: [duct_core, duct_sha256_kernel]
depends_on: []
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: implements
  versioned-persistent-format: implements
  components-pure-data: n/a
---

# L0: Core Foundation

## 职责

`duct_core` is the engine's shared foundation target. It provides math, memory primitives, VFS,
logging/profiling/config/project manifest basics, stable identity values, hash utilities, reflection metadata,
core time primitives, and the `Result<T>`/`ErrorCode` error vocabulary used by higher layers.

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
| Memory | Default, linear, pool, and scratch allocator primitives with explicit ownership. Allocation domain taxonomy, allocation records, leak reporting, `AllocationDesc`, allocator-aware STL adapter aliases/factories, and Fatal OOM/alignment policy are implemented for core allocators — see `foundation-lifetime.md §Memory Domain & Leak/OOM Contract`. |
| Error | `Result<T>`, `Result<void>`, `ErrorCode`, assert/verify helpers. |
| Identity | `Guid`, `AssetId`, `ProjectId`, `EntityHandle` value types and stable UUID parsing/formatting. |
| Hash | Stable type hash, runtime string-id interning, SHA-256, and CRC helpers. |
| Reflection | `TypeRegistry` for component/resource metadata used by serialization-facing code, with stable type-name cross-checks, property collection invariants, property accessor get/set semantics, enforced `ReadOnly`/`Hidden`/`Transient` hints, and enum metadata lookup. |
| Time | `duct::time` owns pure game-time and fixed-step contracts: `GameClock`, `FrameDelta`, and `FixedStepAccumulator`. Platform remains the physical steady-clock source. |
| I/O | VFS path/mount/read helpers plus the fallible UTF-8/native filesystem path codec used at persistence, CLI, and platform boundaries. 当前 VFS 是 owner-thread v0，无内部同步，默认只读。 |
| Logging | Explicit `Result<void>` lifecycle (`Init` / `AddSink` / `Flush` / `Shutdown`), non-throwing file sink factory, observable health counters, emergency console-only pre-init writes, bounded recent-entry ring (`GetRecentRevision` / `ReadRecentDelta` / `SnapshotRecentEntries`), and owned-worker async sink. |
| Profiler | Tracy-facing wrapper macros/functions; direct Tracy use is not public contract. |
| Config | Shared hand-written key/value parser helpers, EngineConfig, and versioned `.ductproj` Project manifests. |

Reflection metadata registered through `TypeRegistry::RegisterComponent()` must describe a coherent
component layout boundary: `schemaVersion` is at least 1, fits the binary object-header u16 width,
and covers every property version; `alignment` is non-zero and power-of-two. The registry accepts
over-aligned metadata as long as it is a valid power-of-two value. Downstream component storage
users must either honor that alignment or reject unsupported storage at their own boundary.

## Not In Core v0

| Topic | Where it belongs |
|---|---|
| Job worker pool and scheduler | `job-system.md` planned module, then ECS scheduler integration. |
| Runtime module registry/lifecycle | `12-application.md` and `foundation-lifetime.md`. |
| Physical steady-clock source | `platform::Timer`; Core time receives raw deltas and never depends on Platform. |
| GPU memory allocator/budget | `03g-gpu-memory.md`, not Core memory. |
| Resource asset database | `06a-asset-identity-database.md`, tool/editor side. |
| Cook/pack/VFS bundle policy | `06c-cook-pack-pipeline.md` and `06d-runtime-resource-resolution.md`. |
| Scene persistent entity identity | `scene-identity-prefab.md`. |
| Project manager UI/templates/recent projects | Editor/tools layers. Core only parses existing `.ductproj` manifests. |

## Core Rules

1. Core must not depend on Platform, Rendering, ECS, Resource, Scene, Editor, or tools.
2. Public value types should be self-contained and cheap to pass by value or reference.
3. Possible failures return `Result<T>`; silent fallback is not a Core error policy.
4. Stable persistent values (`Guid`, `AssetId`) must have canonical parse/format behavior.
5. Runtime handles are allowed as value types but cannot imply persistent identity.
6. Allocation/lifetime ownership is explicit; borrowed views use `span`, `string_view`, pointers, or references only within owner lifetime.
7. Core wrappers must enforce real invariants or cross-platform/error-policy boundaries; do not wrap standard library calls just for naming.
8. VFS 在 v0 中是单线程归属，不得假设共享读访问安全。`Clone()` 复制独立挂载配置；在接收线程 move 后归该线程所有，保留优先级 / fallback / traversal 规则，之后原实例的 mount 变化不影响副本。
9. `StringId` is a runtime-only lookup/cache key owned by a `StringInterner`; it cannot stand in for
   `AssetId`, `SceneEntityId`, stored type identity, or any persistent reference.

## Public Surface Summary

| Namespace/area | Examples |
|---|---|
| `duct::math` | `float2/3/4`, `mat3/4`, `Quat`, `Transform`, geometry/intersection helpers. |
| `duct::memory` | `Allocator`, `DefaultAllocator`, `LinearAllocator`, `PoolAllocator`, `ScratchAllocator`, `ScratchScope`, `StlAllocatorAdapter<T>`, `DomainVector<T>`, `DomainUnorderedMap<K, V>`. |
| `duct::core` identity | `Guid`, `AssetId`, `ProjectId`, typed GUID helpers, entity handle values. |
| `duct::core` error | `Result<T>`, `ErrorCode`, assert/verify utilities. |
| `duct::core` hash | `StableTypeHash`, `StringId`, `StringInterner`, `Sha256` / `Sha256Hasher`, CRC helpers. |
| `duct::core` reflection | `TypeRegistry`, type/property metadata. |
| `duct::time` | `FrameDelta`, `GameClock`, `FixedStepAccumulator`. |
| `duct::vfs` | Mount and read helpers for runtime/tool file access. |
| `duct::io` | `PathFromUtf8`, `PathToUtf8`, `PathToGenericUtf8`, atomic file/directory operations, and VFS support. |
| `duct::log` | Category/level/sink basics, `Config`, `Health`, bounded recent history, emergency flush. |
| `duct::profiler` | Tracy init/shutdown/frame wrappers plus bounded in-process CPU scope recording. |
| `duct::config` | Engine config, `.ductproj` Project manifests, and path resolvers. |

`Sha256Hasher::Update` accepts successive byte spans; `Digest() const` reads the current digest
without consuming the state. `Sha256(span)` uses the same algorithm for one-shot callers.
Its byte-processing translation unit is optimized in Debug without changing the runtime
library or iterator ABI. The digest and incremental API are identical across configurations.

`io::WriteBinaryStreamAtomic` lends its reader a bounded byte buffer until the reader returns zero
at EOF. A reader error, including final source-integrity verification, closes and removes the temp
without replacing the previous target. It shares exclusive temp creation, data flush, close and
replacement with `WriteBinaryFileAtomic`; callers retain their source owner. Directory-entry
power-loss durability is outside this atomic-replacement contract.

`DUCT_PROFILE_SCOPE(name, owner)` borrows a string literal and records begin/end, depth,
Scene/Editor owner and direct-child time. Tracy builds also emit the original named zone.
Application owns `profiler::Recorder`, supplies its monotonic clock and registers Main; enki workers
register their actual scheduler index. The recorder exposes current/latest thread buffers only,
with a 256-completion limit per thread per frame and a dropped count. Disabled guards only check an
inactive atomic pointer and skip clock, TLS, locking and record allocation; `IsEnabled` retains its
existing meaning of Tracy compile-time enablement. Register/unregister and recorder lifetime are
preconditions managed by Application and job-system shutdown.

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
- Implement JobSystem as its own explicit module/contract instead of implying it already exists in Core.

## Memory Contract

> **Status: implemented across B1/B2.** This section summarizes the memory contract declared in
> B0 and implemented for the core allocator primitives. The full rules live in
> `foundation-lifetime.md §Memory Domain & Leak/OOM Contract`.

The memory layer (`DefaultAllocator`, `LinearAllocator`, `PoolAllocator`, `ScratchAllocator`) now follows this
contract summary:

- **Domain taxonomy:** Allocations are tagged with a strongly-typed `AllocationDomain`
  enum (`General` / `Frame` / `Resource` / `Tool` / `GpuAdjacent`). Domain is for aggregated
  statistics and leak attribution only — it is not persisted or used as identity.
- **Allocator ownership:** Allocator instances are constructed and owned by their creating
  subsystem. `DefaultAllocator` is an explicit heap allocator; `LinearAllocator` is an arena;
  there is no global frame allocator or implicit game-loop reset.
  `ScratchAllocator` instances are short-scope arenas owned by their creating subsystem; the
  runtime `JobSystem` owns per-worker scratch arenas and lends them through `JobContext`.
  Tool-domain allocations do not enter the runtime shutdown contract.
- **Leak reporting:** `DefaultAllocator`, `LinearAllocator`, `PoolAllocator`, and
  `ScratchAllocator` expose explicit
  `ReportLeaks()` returning `Result<AllocationReport>`. Live allocations are reported as data in
  an `Ok(report)` result; destructors remain no-fail/no-throw (obeys
  `foundation-lifetime.md §Shutdown 規則` rules 1–2).
- **OOM policy:** Core allocator OOM calls `Fatal` (non-recoverable). This is the fixed
  contract, not a silent fallback.
- **debugName:** `AllocationDesc::debugName` must be backed by a static-lifetime string at
  call sites. No dangling `std::string_view` or `const char*` in allocation records. It is
  runtime-only diagnostic text: do not serialize it, persist it, or treat it as identity (see
  `identity-handles.md §序列化边界`). B5 provides `StringId` / `StringInterner` as the runtime
  utility for future debug-label interning, but B1 allocation records are not migrated here.
- **Allocator-aware STL containers:** `StlAllocatorAdapter<T>` bridges standard containers into
  the core allocator domain/record contract. Usable adapters and factories require an explicit
  `AllocationDomain` and static-lifetime debug label. A default-constructed adapter is an invalid
  sentinel and must fail loudly if used to allocate; it never falls back to a process heap
  or implicit `General`. Direct standard-container swap propagates the adapter policy so unequal
  allocator swaps remain defined; `SwapDomainContainers()` is the stricter helper for call sites
  that require the two containers to keep the same allocator/domain/debug policy.

## Runtime String Interning

`duct::core::StringId` is a compact `uint64` value produced by `StringInterner` for runtime lookup,
debug labels, cache keys, and fast equality checks inside one owner lifetime. The current text hash
uses the core FNV-1a 64-bit implementation (`RuntimeStringIdHash`, backed by `StableTypeHash`) and
is mixed with the interner owner epoch before becoming the `StringId` value. The value is explicitly
**not** a persistent identity. Persistent formats must store the original string, a schema-declared
stable type name/hash pair, or a stable GUID/ID.

`StringInterner` owns the stored strings and returns borrowed `std::string_view` values from
`Find(StringId)`. `Clear()` advances the owner epoch and invalidates all previous `StringId` lookups
for that owner, including when the same text is interned again after the clear. Collisions are
checked on insert: same runtime key and same string returns the existing id; same runtime key with
different text returns an explicit `Err` and never silently aliases.

Threading policy is owner-thread only, matching the VFS v0 pattern. Debug and development builds
capture the construction/move thread and assert cross-thread access; release builds are still not
thread-safe and must be externally owned or synchronized by the caller.

## Time Contract

`duct::time` separates four concepts that must not be collapsed into one owner:

- **steady time:** the physical monotonic source lives in `duct_platform` as `platform::Timer`.
  Core has no dependency on Platform, SDL, or OS clocks.
- **frame delta:** `FrameDelta` records the sanitized raw delta, scaled game delta, cumulative
  game seconds, and frame index produced by `GameClock::Advance()`.
- **game time:** `GameClock` owns pause/time-scale policy. Negative or non-finite raw deltas are
  zero by explicit policy. A `0.0F` time scale is the documented pause-like state: raw time remains
  visible, scaled game time does not advance. Negative or non-finite time scales fail loudly.
- **fixed step:** `FixedStepAccumulator` consumes scaled game deltas and returns a bounded number
  of simulation steps. It owns no clock and is safe to unit-test in isolation.

Application is responsible for injecting `platform::Timer::Tick()` output into `GameClock` once per
frame and passing the resulting `FrameDelta::scaledSeconds` into the fixed-step accumulator. If a
future subsystem needs unscaled simulation time, it must add an explicit API instead of branching
inside the current loop.

## VFS Read Contract

The current VFS is a physical-directory-backed, read-only boundary. It does not expose writable
mounts or atomic write semantics; future write support must introduce an explicit writable-mount
contract instead of overloading the read path.

Read fallback is only a not-found policy:

- `ReadText` and `ReadBinary` check matching mounts in priority order; same priority remains
  first-mounted wins.
- If the candidate file is absent on the current mount, VFS may continue to the next matching
  lower-priority mount.
- If a matching high-priority candidate exists but is a directory or otherwise not a regular file,
  VFS returns `InvalidData` and does not read lower-priority content.
- Path traversal, resolved-path escape, and path-policy failures return `InvalidPath`.
- Metadata or open permission failures return `PermissionDenied` when the platform reports that
  root cause.
- Size/query/read/partial-read failures return `FileCorrupted`.
- `ReadBinary(virtualPath, maxBytes)` rejects a file larger than the optional byte limit before
  allocating its buffer, returning `InvalidData` with path, limit and size. It does not fall back to
  a lower-priority mount. Omitting the limit preserves unrestricted reads.
- `FileNotFound` is reserved for no matching mount or absent candidates across all matching mounts.
- `Exists()` follows the same candidate safety boundary as reads: traversal/root escape, dangling
  or escaping symlinks, and non-regular-file candidates must not report `true`.

Case handling remains delegated to the mounted physical filesystem in v0; callers must not assume
cross-platform case folding. Symlinks are resolved during read candidate validation: dangling
symlinks and symlinks that resolve outside the mount root are rejected as `InvalidPath`. VFS remains
owner-thread only; callers that share it across threads must provide external
ownership/synchronization.

## Engine Config Contract

`EngineConfig::rendering.backend` uses the Core-owned `RenderingBackend::{Vulkan,D3D12}` enum so
persisted config parsing does not depend upward on RHI or Platform types. The optional
`[rendering] backend` string accepts `vulkan` and `d3d12` case-insensitively. An omitted field keeps
the additive compatibility default `Vulkan`; an unknown or malformed supported value returns
`FileCorrupted` and never falls back to another backend. Mapping this Core value to window-surface
intent and RHI backend selection belongs to Application.

Engine config has four distinct outcomes that must not collapse into one fallback: a missing or
unopenable file returns the additive defaults with a warning; a malformed supported key or an
explicitly unsupported value returns `FileCorrupted`; unknown sections and keys are ignored for
forward compatibility. Window booleans accept only literal `true`/`false`.

## Project Manifest Contract

Core owns the minimal project manifest parser because editor, runtime, and future tools all need the
same persistent project identity and content-root contract without depending on Application.

`duct::config::LoadProject()` reads an existing `.ductproj` file with a strict `[project]`
key/value format. Version `1` is the only accepted format. The manifest must provide a non-null
`ProjectId`, project name, `content_root`, `default_scene`, and an optional `engine_config`
relative to the project root. Missing required keys, duplicate keys, unknown keys/sections, absolute
paths, root-relative paths, traversal, missing content roots, and missing project-owned engine
configs return `Err`; there is no path-hash identity or generated GUID fallback. A missing project
file, an unsupported version, and a malformed document are also `Err`: project fields are required,
not default-filled.

Both `LoadProject` and `ParseProjectManifest` accept at most 1 MiB and return `FileCorrupted`
before field parsing when the manifest exceeds that budget. The file entry opens once and reads
at most the limit plus one byte; the byte-span entry checks its size before copying.

`LoadProject(const std::filesystem::path&)` and
`LoadEngineConfig(const std::filesystem::path&)` accept native filesystem paths. Manifest v1 path
fields are decoded from UTF-8 and written with `PathToGenericUtf8` so persisted separators remain
forward slashes without changing the v1 schema.

The `.ductproj` grammar is intentionally **not full TOML**. V1 accepts exactly one `[project]`
section, `key = value` assignments, quoted string values for text/path fields, integer `version`,
line comments after `#` outside quoted strings, and blank lines. Arrays, nested tables, dotted keys,
multi-line strings, inline tables, and arbitrary TOML value types are outside the current contract.
Agents and tools must not treat `.ductproj` as a general TOML document unless a future format version
explicitly changes this grammar.

`ResolveContentPath()` and `ResolveDefaultScenePath()` are the writable-path
counterparts to the read-only VFS contract. They resolve project-relative paths under the manifest's
content root and reject traversal/root escapes before callers write files.

## Logging Failure Model

`duct::log::GetLevel()` reads the process-wide threshold set by `SetLevel()`. It does not
include any per-category filtering.

Core logging no longer treats initialization failure as an implicit console-only fallback:

- `duct::log::Init(const Config&)`, `AddSink`, `Flush`, `EmergencyFlush`, and `Shutdown`
  return `Result<void>`.
- `FileSink::Create(path, truncate)` reports open failure through `Result`; file sink open failure
  does not throw and does not auto-disable file logging.
- `Write` / `WriteAt` and the `DUCT_LOG_*` macros remain `void` for call-site ergonomics. Sink
  write failures are recorded in `Health` and surfaced by the next `Flush` / `Shutdown`.
- `Health` retains full optional first/last `Error` snapshots. Multiple sink failures preserve
  the first failure as root and attach later failures through `related`; structured diagnostics use
  `WriteErrorAt` / `DUCT_LOG_ERROR_OBJECT` rather than logging only `Error::Message()`.
- Writes before explicit `Init` use a minimal emergency console-only path and set
  `Health::implicitConsoleOnly`; this path does not attempt file sink creation and is not counted
  as a sink failure by itself.
- `EmergencyFlush()` synchronously flushes current sinks and is the fatal/crash boundary; callers
  must not rely only on an async worker to persist fatal diagnostics.
- The logger's bounded recent-entry ring exposes three read APIs: lock-free `GetRecentRevision()`
  for idle skip, `ReadRecentDelta(afterSequence)` for entries newer than a cursor (a cursor behind
  the live window, including `0`, returns the current window with `resetRequired`), and
  `SnapshotRecentEntries()` for a full current-window copy used by tests, benches, and callers
  that need the entire live window at once.


## Configuration Ownership

`EngineConfig` is a value loaded at startup; Project manifests are parsed and validated values
used by their explicit owners. Core does not provide a mutable console-variable registry or a
runtime config snapshot publication service. Worker operations must receive owned input values
or borrow immutable configuration for a lifetime guaranteed by the submitting owner.

## 设计决策

| 决策 | 理由 |
|---|---|
| Core is the root layer | Higher modules need common values and error vocabulary without reverse dependencies. |
| Identity lives in Core | Resource, Scene, Save, Editor, and tools need stable UUID values without depending on one another. |
| Project manifests live in Core config | Runtime, editor, and tools need the same `.ductproj` parser and path invariants; placing it beside `EngineConfig` avoids an application-layer dependency and avoids a new module for a small shared format. |
| JobSystem is split out | The old doc described a future fiber scheduler as if it already existed. |
| Lifetime is split out | Ownership/shutdown vocabulary is cross-cutting and should not be buried in math/memory docs. |

## 被依赖

- All engine modules use Core values, math, identity, error, and utility APIs.
- `01-core/error-policy.md`, `foundation-lifetime.md`, and `identity-handles.md` constrain how Core concepts are used.
