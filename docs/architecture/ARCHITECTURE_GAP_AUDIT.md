# Architecture Gap Audit - Foundation Skeleton

> Status: repo-grounded audit, generated from current docs/code review on 2026-06-02.
> Follow-up: the P0 skeleton docs named below have now been added. Keep this file as the
> rationale/backlog for P1 giant-doc cleanup and P2 hardening, not as the live module index.
> Purpose: identify missing low-level engine architecture contracts before expanding feature docs.

## Executive Summary

The current architecture has broad feature coverage, but the low-level engine skeleton is too thin.
Several docs describe mature future systems while the code is still v0, which makes later agents
likely to treat planned behavior as implemented contract.

The immediate fix is not to add more feature modules. The fix is to split and harden the foundation
contracts that every feature will depend on: lifetime, identity, asset database, job scheduling,
scene identity, GPU memory/sync, frame resources, testing gates, and current-vs-planned status.

## Current Repo Truth

| Area | Covered Now | Thin Or Missing | Key Evidence |
|---|---|---|---|
| Error handling | `Result<T>`, `ErrorCode`, assert policy exist | Some docs still promise broader diagnostics than code | `engine/core/error/result.h`, `engine/core/error/error_code.h`, `docs/architecture/01-core/error-policy.md` |
| Identity | `Guid`, `AssetId`, runtime generation handles exist | No unified handle/ID/lifetime contract doc | `engine/core/identity/asset_id.h`, `engine/resource/resource_handle.h`, `engine/rendering/rhi/rhi_handles.h` |
| Memory | Default/linear/pool allocators exist | No allocation domain, container adapter, leak report, OOM policy alignment | `engine/core/memory/*`, `tests/unit/core/test_allocator.cpp`, `docs/architecture/01-core/02-core-foundation.md` |
| Application ownership | `Application` owns services; `EngineContext` is non-owning | No phase guard, service lifetime matrix, borrowed-pointer rules | `engine/application/internal/application_internal.h`, `engine/application/engine_context.h`, `engine/application/application.cpp` |
| Resource pipeline | AssetId, manifest v2, importer-side asset DB, mount/load chain exist | No project asset DB, import graph, cook/pack, hot reload, migration policy | `engine/resource/*`, `tools/asset_database/*`, `tools/asset_importer/*`, `tools/asset_manifest_io/*` |
| ECS | `World`, `System::OnUpdate`, ECB v0, pure data components exist; `duct_jobs` exists separately and is Application-owned | No scheduler DAG, sync stages, ECS job integration, or thread ownership guards | `engine/ecs/world.h`, `engine/ecs/system.h`, `engine/ecs/ecb.cpp`, `engine/jobs/job_system.h` |
| Scene persistence | Scene serializer v6, `SceneEntityId`, `SceneId`, SceneWorld remap, and unknown-component passthrough now exist | Prefab override/save-delta/cross-scene upper formats still need explicit schemas | `engine/scene/scene_serializer.cpp`, `docs/architecture/02-systems/25-save-system.md`, `docs/architecture/02-systems/scene-identity-prefab.md` |
| Rendering | Vulkan 1.3, swapchain, dynamic rendering, Sync2, descriptors v0, depth v0 exist | No GPU allocator/VMA contract, FrameGraph compiler/barriers/aliasing, pipeline cache, shader reflection, frame resource lifetime | `engine/rendering/**`, `docs/architecture/01-core/03a-rendering-rhi.md`, `docs/architecture/01-core/03b-gpu-runtime.md` |
| Testing | Many unit/integration/GPU labels exist | Testing doc count is stale; no golden image/perf baseline gate | `tests/**/CMakeLists.txt`, `.github/workflows/ci.yml`, `docs/architecture/05-infrastructure/28-testing.md` |

## P0 - Must Fix Before More Feature Architecture

### 1. Foundation Lifetime Contract

Problem:
`02-core-foundation.md` mixes memory, time, VFS, logging, CVar, JobSystem, TypeRegistry, and
future allocator goals. It does not give a single vocabulary for ownership and shutdown.

Required doc:
`docs/architecture/01-core/foundation-lifetime.md`

Must define:
- `owning`, `borrowed`, `transient`, `persistent`, `frame-local`, `cached`, `backend-private`
- destructor no-fail rule; failures happen in explicit `Shutdown()` or are logged during destruction
- service owner matrix: Application, render paths, runtime registries, RHI backend, tool-only services
- shutdown phases and what references are invalid after each phase
- pointer/reference caching rules for `EngineContext`
- GPU lifetime rule: CPU destruction cannot invalidate GPU-used resources before the relevant fence/timeline retirement

Anti-shortcut:
Do not let a non-owning pointer, runtime handle, or frame-local pointer escape into persistent state.

### 2. Identity And Handles Contract

Problem:
`EntityHandle`, `ResourceHandle<T>`, RHI handles, `AssetId`, and `ResourceRef<T>` each have partial
rules, but no unified boundary says what can be serialized and what cannot.

Required doc:
`docs/architecture/01-core/identity-handles.md`

Must define:
- persistent IDs: `Guid`, `AssetId`, future `SceneEntityId`
- runtime handles: `EntityHandle`, `ResourceHandle<T>`, RHI handles
- cached reference types: `ResourceRef<T>` v0 and future `AssetRef<T>` split
- invalidation model: generation/index, null values, stale handles, owner registry lifetime
- serialization rule: only persistent IDs and versioned data can be saved; runtime handles/pointers never can

Anti-shortcut:
No path hash, filename hash, record index, entity creation order, runtime handle, test mapping, or VFS path may become stable public identity.

### 3. Project Asset Database And Import Graph

Problem:
The code has an importer-side asset database and `.ductmanifest` v2, but no project-level asset
database contract. Docs mention cook/pack/hot reload as if the pipeline exists.

Required docs:
- `docs/architecture/02-systems/06a-asset-identity-database.md`
- `docs/architecture/02-systems/06b-import-graph.md`
- `docs/architecture/02-systems/06c-cook-pack-pipeline.md`
- `docs/architecture/02-systems/06d-runtime-resource-resolution.md`

Must define:
- source asset identity vs generated artifact identity
- project-owned asset database path and versioning
- import settings, source hash, output artifacts, dependency edges, deleted/moved source behavior
- `.ductmanifest` role as import-output metadata, not a project database or packed bundle manifest
- cook cache, platform profile, deterministic output, interrupted run recovery
- pack/bundle manifest and runtime mount semantics
- hot reload transaction: failed reload keeps old resource and reports error

Anti-shortcut:
Runtime must not link importer/database/JSON/Assimp targets to load shipping assets.

### 4. JobSystem, ECS Scheduler, And ECB Semantics

Problem:
Docs promise a System DAG, broad JobSystem integration, and thread-local ECBs, but current ECS code
still has only `System::OnUpdate()` and a simple sequential ECB queue. `duct_jobs` v0 and
Application ownership now exist, and renderer culling is the first runtime consumer; ECS scheduling
is still not job-backed.

Required docs:
- `docs/architecture/01-core/job-system.md`
- `docs/architecture/01-core/ecs-scheduler.md`
- `docs/architecture/01-core/ecs-command-buffer.md`

Must define:
- as-built state: current `duct_jobs` target/API, Application ownership, and renderer culling consumer
- remaining gap: no ECS Scheduler integration, no scheduler-declared component access metadata, no thread-local ECB
- job API, worker model, counters, shutdown, `ParallelFor`, debug hooks
- system metadata: stage, read/write component access, resource access, ordering constraints
- scheduler DAG build, cycle errors, parallel buckets, sync points
- `World` write access rules during system execution
- ECB ordering, merge/coalesce rules, playback error policy, iteration-safety contract

Anti-shortcut:
Do not call the current `std::function` ECB queue parallel-safe, and do not allow structural `World`
mutation during system execution without an explicit sync point.

### 5. Scene Entity Identity And Prefab Boundary

Problem:
This gap has been closed for base scene persistence: `SceneSerializer` v6 stores `SceneEntityId`
tables, self-describing component records, and parent links by persistent ID, not record
order/runtime handles. The remaining work is the upper prefab/save-delta/cross-scene format
boundary; it must build on the existing persistent ID contract rather than adding runtime
compatibility for obsolete layouts.

Required doc:
`docs/architecture/02-systems/scene-identity-prefab.md`

Must define:
- `SceneEntityId` as stable persistent identity
- runtime `EntityHandle` remap table per loaded scene
- prefab asset identity and instance identity
- override paths and component property path rules
- save/editor boundary: scene/prefab/save data stores persistent IDs, not runtime handles

Anti-shortcut:
Do not use entity name/tag, record order, parent index, or runtime handle as persistent scene identity.

### 6. Rendering GPU Foundation Contracts

Problem:
RHI/GPU docs contain industrial targets, while current code is still v0 in several areas: raw Vulkan
memory allocation, manual/local barriers, bounded explicit descriptor pools rather than bindless or
frame pools, synchronous upload, no pipeline cache, no shader reflection.

Required docs/updates:
- update `docs/architecture/01-core/03a-rendering-rhi.md`
- split `docs/architecture/01-core/03b-gpu-runtime.md`
- expand `docs/architecture/01-core/03d-gpu-upload.md`
- add `docs/architecture/01-core/03e-descriptor-bindless.md`
- add `docs/architecture/01-core/03f-pipeline-cache.md`
- add `docs/architecture/01-core/03g-gpu-memory.md`
- add `docs/architecture/01-core/03h-frame-resources-sync.md`

Must define:
- public RHI-native types only; Vulkan `Vk*` examples must be backend-private
- GPU allocator/VMA/budget/tracking boundary before aliasing/residency APIs
- FrameGraph compiler phases: resource lifetime, pass culling, barrier generation, aliasing
- descriptor ownership: global vs transient pools, per-frame reset, stale descriptor safety
- upload staging ring, queue/timeline ownership, retirement, `WaitingForGpuUpload`
- pipeline cache key/versioning and driver/device compatibility
- shader reflection ownership of bind group layout and push constant contracts
- frame resources: command pools, dynamic UBOs, upload chunks, descriptor reset, fence/timeline values

Anti-shortcut:
Do not present bounded explicit descriptor pools as bindless/global-frame descriptor ownership, do
not add FrameGraph aliasing without a real hazard model, and do not claim shader system completeness
until reflection owns layout contracts.

### 7. Testing Gates Truth

Problem:
Testing docs are stale. Current CI and local presets differ; GPU tests exist but are mostly opt-in
and not golden/pixel correctness gates.

Required doc:
`docs/architecture/05-infrastructure/testing-gates.md`

Must define:
- actual current CI matrix vs local Windows/MSVC/clang-cl verification
- default CTest scope and GPU/window opt-in semantics
- golden image/pixel compare requirements
- perf benchmark baselines, thresholds, and non-flaky runner policy
- portability gates: gcc, clang, clang-cl, GPU presets, WSL/VM route

Anti-shortcut:
Skipped GPU/window tests are not rendering correctness. Benchmark output is not a perf gate without
baseline artifacts and thresholds.

## P1 - Split Existing Giant Docs

| Existing Doc | Problem | Status | Remaining Action |
|---|---|---|---|
| `01-core/02-core-foundation.md` | Too broad; mixes v0 and future systems | Compact index done | Remaining targeted cleanup only as follow-up foundation docs evolve |
| `01-core/04-ecs.md` | Mixes ECS storage, scheduler, ECB, prefab | Compact index done | Remaining targeted cleanup for scheduler/ECB/prefab references |
| `02-systems/06-resource.md` | Mixes runtime resource, importer, cook, pack, hot reload | Compact index done | Remaining targeted cleanup for status wording and cross-links |
| `01-core/03b-gpu-runtime.md` | Mixes upload, descriptor, bindless, memory, pipeline cache | Compact index done | Remaining targeted cleanup for concrete GPU topic links |
| `01-core/threading-model.md` | Tries to specify every subsystem's threading model | Not yet converted | Keep ownership matrix; link JobSystem/ECS/RHI/resource async docs |
| `05-infrastructure/28-testing.md` | Stale counts and overbroad planned gates | Compact index done | Remaining targeted cleanup for exact gates and CI matrix truthing |
| `05-infrastructure/29-tools-cli.md` | Mixes implemented importer with future cook/pack/project generator | Not yet converted | Split implemented tools from planned cook/pack flow |
| `05-infrastructure/12-application.md` | Mixes as-built app owner with future module system | Not yet converted | Split current lifecycle from planned module registry/system |

## P2 - Later Hardening

- Logging/diagnostics: separate v0 sink/global state from async/ring-buffer/minidump future.
- VFS/path/time: canonical virtual paths, case rules, symlink policy, mtime/hash policy, steady/game/simulation time split.
- GPU debug markers/profiling: command labels, GPU timestamp queries, Tracy integration, capture workflow.
- Asset dependency expansion: broaden manifest edges beyond material albedo texture.
- Hot reload editor UX and rollback status reporting.
- Benchmark gates: stable runner, baseline artifacts, thresholds, trend reporting.

## Suggested Implementation Order

| Batch | Scope | Status | Expected Output |
|---|---|---|---|
| A | Foundation docs | Compact index done; remaining targeted cleanup | `foundation-lifetime.md`, `identity-handles.md`, layer/title cleanup |
| B | Resource pipeline docs | Compact index done; remaining targeted cleanup | 06a-06d docs, stale serialization/resource handle text fixed |
| C | ECS execution docs | Compact index done; remaining targeted cleanup | `job-system.md`, `ecs-scheduler.md`, `ecs-command-buffer.md` |
| D | Scene identity docs | Skeleton added | `scene-identity-prefab.md`, save/prefab boundary clarified |
| E | Rendering GPU docs | Compact index done; remaining targeted cleanup | RHI/GPU Runtime split, frame resource/sync docs, GPU feature profile truthing |
| F | Testing docs | Compact index done; remaining targeted cleanup | `testing-gates.md`, stale test counts/CI matrix corrected |
| G | Index cleanup | Partially done | Remaining targeted cleanup for docs not yet converted; update ArchMap front-matter, regenerate outputs when appropriate |

## Stop Conditions

- Stop if a proposed doc would require changing current code contracts without an implementation plan.
- Stop if a doc claims a feature is implemented when code only has TODO/planned text.
- Stop if a persistent format or identity contract uses path, runtime handle, record order, or temporary mapping.
- Stop if a new module boundary would introduce reverse dependency in ArchMap.

## Verification For Docs-Only Batches

Run after each batch:

```powershell
archmap check
archmap generate
pytest tools/archmap/tests
git diff --check
```

Run build/ctest only when a batch changes source, CMake, or test registration.
