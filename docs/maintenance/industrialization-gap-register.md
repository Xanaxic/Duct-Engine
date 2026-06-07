# Duct Engine Industrialization Gap Register

> Status: rolling scan. First pass 2026-06-03; second pass 2026-06-03 added IG-057–IG-069 (memory-safety, determinism, concurrency, swapchain robustness, and verification-infra gaps found by a code-grounded re-audit).
> Purpose: record global industrialization gaps before writing implementation plans.
> Rule: this is not an implementation plan. Add findings here first; write focused plans later. The ordered remediation is in `industrialization-foundation-plan.md`.
> Convention (IG-057+): every entry carries a `Locking gate` — the test/CI gate that must land with the fix so a later change cannot silently revert it or re-freeze v0 behavior (see IG-033/034/035 for why). Backfill older entries opportunistically.

## Reading Order For Agents

1. Fix P0 identity and persistence risks before adding higher-level engine features.
2. Fix P1 resource/GPU lifetime and ownership risks before adding hot reload, editor asset workflows, streaming, or async loading.
3. Fix P2 memory/GPU allocation policy before scaling rendering, streaming, or frame graph aliasing.
4. Treat P3/P4 as follow-up hardening unless a concrete feature depends on them.
5. Treat P5 as contract hardening: tests must stop preserving temporary v0 behavior as long-term engine truth.

## P0 - Identity And Persistence

### IG-001 Asset database identity depends on output path

- Problem: `latestOutputPath` participates in the asset identity key, so changing output location creates a new `AssetId`.
- Evidence: `tools/asset_database/asset_database.cpp` builds `EntryKey(sourcePath, kind, slot, latestOutputPath)` and reuses IDs only when output path also matches; `tests/unit/tools/test_asset_database.cpp` currently asserts different output paths get different IDs.
- Risk: output artifact path becomes part of persistent identity; this can recreate the old "path as identity" failure mode.
- Required direction: asset identity must be source/importer/subasset stable; latest output path is mutable metadata.

### IG-002 Scene persistence lacks stable entity identity

- Problem: scene save maps parent links through runtime `EntityHandle` to record index.
- Evidence: `engine/scene/scene_serializer.cpp` uses `unordered_map<EntityHandle, uint32_t>` and writes parent index metadata.
- Risk: record order and runtime handles cannot support prefab overrides, editor diffs, save deltas, or cross-scene references.
- Required direction: introduce persistent `SceneEntityId` and load-time remap to runtime `EntityHandle`.
- Resolution (2026-06-07): added `core::SceneEntityId` (strong-typed 128-bit GUID), a `SceneId` pure-data component, and a SceneWorld-owned bidirectional `SceneEntityId <-> EntityHandle` remap rebuilt on load/`RebuildIndices`. Scene format bumped to v4: a SceneEntityId table replaces record-order identity and parent links are stored by `SceneEntityId`, not record index. v4 is a clean break — pre-v4 files are hard-rejected with `SchemaVersionMismatch` (no real assets to migrate). Prefab asset/instance/override/save-delta layers remain `planned` in `scene-identity-prefab.md`.
- Locking gate: `SceneEntityIdStableAcrossSaveLoad`, `ParentLinkResolvesBySceneId`, `NullSceneIdRejected`, `DuplicateSceneIdRejected`, `RejectsPreV4Versions`, and `GoldenV4LayoutRoundtrip` (committed golden header + id-table layout) in `tests/unit/scene/test_scene_serializer.cpp`, plus a `static_assert(std::endian::native == std::endian::little)` on the format; labeled `persistence;asset-identity`.

### IG-003 Runtime handles still need a stricter public-boundary audit

- Problem: runtime handles exist across ECS, Resource, RHI, and GPU caches; the docs now say they are non-persistent, but code paths need continued audit.
- Evidence: `EntityHandle`, `ResourceHandle<T>`, RHI handles, and cache keys are widely used in `engine/**`.
- Risk: a later feature may serialize or expose a runtime handle as stable identity.
- Required direction: only GUID-like persistent IDs cross disk/editor/project boundaries; runtime handles stay owner-local.

### IG-019 Serialization can persist `EntityHandle`

- Problem: the generic binary serializer supports `PropertyType::EntityHandle`, even though runtime entity handles are not stable persistent identity.
- Evidence: `engine/serialization/reflection_registry.h` maps `EntityHandle` to a serializable property type; `binary_writer.cpp` and `binary_reader.cpp` write/read handle index and generation.
- Risk: a future component can accidentally store runtime handles on disk and make old save/prefab/editor data depend on runtime allocation order.
- Required direction: persistent formats must forbid `EntityHandle` unless explicitly marked transient or replaced by persistent scene/entity IDs.

### IG-020 Importer sidecar identity is coupled to mesh output layout

- Problem: material/texture sidecar output names are derived from mesh output stem plus slot, then passed into asset database identity lookup.
- Evidence: `tools/asset_importer/material_asset_output.cpp` builds `model_<slot>.ducttexture/.ductmaterial` paths and passes those output paths to `FindOrCreateAsset`.
- Risk: changing output layout or naming policy can churn AssetIds even when source asset and subasset identity did not change.
- Required direction: sidecar output path is artifact metadata. If the sidecar represents a persistently referenceable source subasset, its `AssetId` is stored in the parent `.ductmeta` under a semantic subasset key and does **not** include importer profile, source content hash, platform, or output filename. Cook output identity is a separate `ArtifactId` derived from source `AssetId` + content/profile/platform/subasset key.

### IG-057 Asset and artifact identity generation is non-deterministic

- Problem: `GenerateGuidV4` seeds a thread-local Mersenne Twister from `std::random_device`; today the importer/asset database can mint source/project `AssetId`s randomly per run unless an existing DB entry is reused, and cook/import artifact identity has no deterministic derivation path.
- Evidence: `engine/core/identity/guid.cpp:34-42` uses `static thread_local std::mt19937_64 rng{std::random_device{}()}`; importer and asset database mint identity through random GUIDs in the DB path instead of a persistent source sidecar, and artifact IDs are not content/profile/platform-derived.
- Risk: reimporting the same source or rebuilding the same cook output can produce different IDs; builds are not reproducible; two machines/cooks cannot agree on identity; diffs and caches churn.
- Required direction: separate two identity classes. `AssetId` (source/project identity) is **persisted once in a per-source meta sidecar (`<source>.ductmeta`) that travels with the file** (Unity `.meta` model) — a random v4 is fine because it is stored and reused; it must **never be derived from path** (path-as-identity is the anti-pattern in `docs/standards/stable-guid-identity.md`; path is mutable locator and the asset database degrades to a rebuildable index). `ArtifactId` (cook output) is **deterministically derived** from `AssetId + sourceContentHash + importerProfile + subassetKey + platform/format` (reproducible bake). `AssetId` and `ArtifactId` must be distinct compile-time types (no implicit conversion). Couples to IG-021/IG-001; governed by OVR-000.
- Locking gate: a move-stability test (move source + its `.ductmeta` → same `AssetId`); a DB-rebuild test (delete DB, keep sidecars → same `AssetId`); a duplicate-`assetId` hard-error test; a re-cook test asserting identical `ArtifactId`; a `static_assert` that `ArtifactId` is not convertible to `AssetId`; random v4 confined to a documented allowlist.

### IG-058 Persistent binary formats have no endianness contract

- Problem: scene and reflected-binary writers emit native-endian integers with no endianness tag, byte-order normalization, or compile-time guard.
- Evidence: `engine/serialization/binary_writer.cpp` `WriteU32/WriteU64` copy native bytes; `engine/scene/scene_serializer.cpp` hardcodes a little-endian magic; there is no `static_assert(std::endian::native == std::endian::little)` and no per-field swap.
- Risk: files written on a little-endian host silently misread on a big-endian target/tool; the format claims a portability it does not have.
- Required direction: this engine is PC-only (Windows/Linux, both little-endian), so mandate little-endian as a documented format invariant via `static_assert(std::endian::native == std::endian::little)` in writer/reader. Do not build a dual-mode endianness-tag + runtime-swap path; revisit only if a big-endian target ever becomes real.
- Locking gate: the compile-time endianness assertion plus a committed golden-blob round-trip test.

### IG-059 On-disk type hash has no collision detection

- Problem: reflected serialization keys both the type registry and the on-disk type table by a 64-bit `StableTypeHash`; two distinct type names that collide are conflated, and the type name that is stored on disk is never cross-checked on read.
- Evidence: `engine/serialization/reflection_macros.h:54` registers via `registry.Contains(StaticTypeHash())` (cannot distinguish a real duplicate from a collision); `binary_writer.cpp:137,325` key `typeIndexMap` by hash; the reader resolves purely by hash at `binary_reader.cpp:148` (`GetComponentType(typeHash)`) and ignores the stored name read at `:103-105`.
- Risk: a future type-name collision, or a change in the hashing scheme, is undetectable even though the name needed to detect it is already on disk.
- Required direction: detect hash collisions at registration (reject two distinct names with the same hash) and verify the on-disk stored name against the registered name on load. Complements the compile-time name-stability guard already planned for type hashing (tech-debt A1).
- Locking gate: a registration test that forces a synthetic collision and asserts a hard error; a load test that rejects a name/hash mismatch.

## P1 - Resource Lifetime And Asset Runtime

### IG-004 Resource registry is path-indexed at runtime

- Problem: `ResourceRegistry` loads, finds, and caches by normalized path, while `AssetRegistry` maps `AssetId` to path.
- Evidence: `engine/resource/resource_registry.h` owns `pathIndex_` and `Load/FindLoaded` accept paths.
- Risk: current v0 is workable, but higher-level systems must not treat path lookup as the stable API.
- Required direction: editor/project/runtime entry points should resolve from `AssetId`/`ResourceRef`; path remains backend/VFS detail.

### IG-005 Manual resource refcount is not an ownership policy

- Problem: `ResourceBase` has manual `AddRef/Release`; handles do not own or release automatically.
- Evidence: `ResourceRegistry::Load` bumps refcount on same-path load and `Unload` decrements it.
- Risk: leaks or premature unloads once async loading, hot reload, or editor previews share resources.
- Required direction: define explicit resource ownership policy, handle semantics, unload rules, and cache invalidation events.

### IG-024 Loaded-resource lookup does not acquire ownership

- Problem: `FindLoaded` and `ResolveRef` can return/cache an already-loaded handle without increasing ownership accounting.
- Evidence: `ResourceRegistry::FindLoaded` returns handles without `AddRef`; `ResolveRef` caches the found handle; tests currently lock "FindLoaded no AddRef" behavior.
- Risk: one caller can unload a resource while another `ResourceRef` or load ticket still holds a cached handle.
- Required direction: distinguish non-owning lookup from ownership acquisition, or define handle lifetime so resolved references cannot be invalidated accidentally.

### IG-006 GPU caches key by runtime `ResourceHandle`

- Problem: scene renderer GPU caches use `ResourceHandle<T>` as the key and clear only via `DestroyAll`.
- Evidence: `GpuMeshCache`, `GpuTextureCache`, and `GpuMaterialCache` store unordered maps keyed by resource handles or material keys.
- Risk: resource unload/reload can leave stale GPU-side entries unless lifecycle signals are added.
- Required direction: GPU caches need invalidation/retirement tied to resource lifecycle and GPU fence/timeline retirement.

### IG-025 GPU object destruction lacks retirement routing

- Problem: RHI and scene renderer paths can directly destroy buffers, textures, samplers, and cached GPU objects.
- Evidence: Vulkan `Destroy*` paths free objects immediately; scene renderer cache `DestroyAll` calls RHI destroys directly.
- Risk: destroying a GPU object before submitted command buffers finish can produce validation errors or GPU use-after-free.
- Required direction: normal runtime destruction must route through fence/timeline retirement, with direct destroy reserved for proven idle shutdown paths.

### IG-007 `ResourceRef` mixes persistent ref and transient cache

- Problem: `ResourceRef<T>` contains persistent `AssetId` plus mutable transient cached handle.
- Evidence: `engine/resource/resource_ref.h` documents `assetId` as serialized and `cachedHandle` as transient.
- Risk: current serialization guard is acceptable, but thread safety and future async assumptions remain fragile.
- Required direction: later split pure `AssetRef<T>` from resolved runtime handle, or enforce stronger cache synchronization.

### IG-026 ResourceLoadQueue readiness is detached from registry lifetime

- Problem: load tickets store `Ready` independently from current `ResourceRegistry` state.
- Evidence: `ResourceLoadQueue` documents that unload after ready leaves progress as ready; `GetReadyHandle` later resolves through the current registry/path state.
- Risk: a ticket can report ready while its resource was unloaded, reloaded, or generation-invalidated.
- Required direction: load queue readiness must be tied to registry generation/lifetime, or explicitly become a non-owning historical completion record.

### IG-021 Import settings and source content are not first-class asset identity inputs

- Problem: current importer CLI exposes input/output/asset-db/force, while material/mesh import behavior is mostly fixed code defaults.
- Evidence: `tools/asset_importer/main.cpp` parses no import profile/settings beyond paths and force; `assimp_mesh_import.cpp` uses fixed conservative import flags and default material fallbacks.
- Risk: changing importer defaults can silently change generated artifacts without a project-visible import profile, source hash, or cache invalidation contract.
- Required direction: project asset database needs source hash, importer version/profile, import settings, and stable subasset keys.

### IG-022 Manifest dependency graph is too narrow

- Problem: manifest validation only accepts material -> albedo texture dependency shape.
- Evidence: `engine/resource/asset_manifest.cpp` rejects dependency usages other than `Albedo` and requires `Material` to `AlbedoTexture`.
- Risk: later normal/metallic-roughness/emissive/mesh/material dependencies can be bolted on ad hoc and break load planning assumptions.
- Required direction: dependency usage model must cover all material/resource edges before broader asset-to-frame work expands.

### IG-027 Persistent asset formats have versions but no migration contract

- Problem: `.ductmanifest` and project asset database JSON are versioned, but unsupported versions hard-fail.
- Evidence: manifest validation and JSON parsing accept only current v2; asset database parsing accepts only current schema version.
- Risk: once projects rely on these files, schema evolution can only break loading unless migration/compatibility rules exist.
- Required direction: define migration policy, compatibility window, diagnostic behavior, and rollback expectations for persistent asset metadata.

### IG-060 ResourceRegistry has no concurrency or reentrancy contract

- Problem: `ResourceRegistry` mutates `pathIndex_`, `slots_`, `freeList_`, and refcounts with no lock/atomic, and a same-path `Load` issued during an in-flight load can double-count.
- Evidence: `engine/resource/resource_registry.h:79-83` declares plain containers; `Load/FindLoaded/Unload` mutate them unguarded; no load-in-progress state separates the first load from a concurrent same-path load (`:109-124`).
- Risk: once async loading, streaming, or editor previews touch the registry from more than one thread, the index/slot vectors race and refcounts corrupt.
- Required direction: define and enforce the registry's threading model (single-thread-owned vs internally synchronized) and a load-in-progress state; do not let async features assume thread-safety that is not present.
- Locking gate: a documented thread-safety contract plus a TSan test exercising concurrent `Load`/`FindLoaded`/`Unload`, or an assertion that rejects cross-thread use.

### IG-061 GPU caches are unbounded with no eviction

- Problem: mesh/texture/material GPU caches grow without a capacity bound or eviction policy; the only removal is `DestroyAll`.
- Evidence: `engine/rendering/scene_renderer/gpu_mesh_cache.h`, `gpu_texture_cache.h`, and `gpu_material_cache.h` hold unbounded `unordered_map`s cleared only en masse.
- Risk: long editor/runtime sessions with streaming or churn grow GPU memory monotonically. Distinct from IG-006 (keying/invalidation) — this is the absence of a budget/eviction policy.
- Required direction: eviction is downstream of GPU retirement (IG-025) — destroying a cached GPU object mid-session without a fence-gated retirement queue is a use-after-free. Until that queue exists, caches may only do memory accounting + budget warnings, never direct destroy for eviction. Real bounded eviction (LRU or budget-driven) lands only after a minimal retirement queue.
- Locking gate: first, an audit/assertion that cache code issues no direct RHI destroy for eviction; later (post-retirement) a test that churns N > capacity resources and asserts bounded residency.

## P2 - Memory, Allocation, And GPU Memory

### IG-008 Allocators exist but do not define engine allocation policy

- Problem: default/linear/pool allocators exist, but allocation domains, budgets, container integration, debug naming, leak reporting, and OOM behavior are not yet a system.
- Evidence: `engine/core/memory/*` implements allocator classes; allocation failure paths call `Fatal`.
- Risk: memory use cannot be audited or budgeted at engine scale.
- Required direction: define allocation domains, per-system budgets, allocation tagging, report format, and OOM policy.

### IG-009 GPU memory still uses raw Vulkan allocations

- Problem: buffers/textures allocate one `VkDeviceMemory` per resource.
- Evidence: `vk_buffer.cpp` and `vk_texture.cpp` call `vkAllocateMemory`/`vkFreeMemory` directly.
- Risk: fragmentation, allocation count limits, poor budget tracking, no residency policy.
- Required direction: introduce GPU allocator boundary, likely VMA or equivalent backend-private allocator, before aliasing/residency features.

### IG-010 Frame-local and service lifetime rules need code enforcement

- Problem: lifetime docs now exist, but code still relies mostly on ownership conventions and destructors.
- Evidence: `EngineContext` is non-owning; render paths and registries hold borrowed service pointers.
- Risk: later systems can cache borrowed services past shutdown or frame boundaries.
- Required direction: add enforceable lifetime phases, borrowed-pointer rules, and shutdown ordering checks where needed.

### IG-040 Allocator integration is not connected to runtime storage

- Problem: allocator classes exist, but engine containers, resource registries, ECS storage, scene caches, and application services mostly use default STL/EnTT allocation.
- Evidence: `ResourceRegistry` owns standard containers; `World` owns `entt::registry`; application services are built with `std::make_unique`.
- Risk: memory cannot be budgeted, tagged, or attributed by engine domain once resources, ECS, and editor workloads scale.
- Required direction: define allocator domains and container/resource/ECS integration points before treating the allocator layer as production memory infrastructure.

### IG-041 CPU and GPU allocation failure policy is split

- Problem: CPU allocator exhaustion calls `Fatal`, while Vulkan OOM paths return `Result` errors.
- Evidence: default/linear/pool allocator exhaustion paths abort; Vulkan result mapping exposes `OutOfMemory`.
- Risk: upper layers cannot consistently decide recover, degrade, restart subsystem, or terminate.
- Required direction: define per-domain OOM policy and fatal/recoverable boundaries for runtime, editor, tools, CPU memory, and GPU memory.

### IG-042 Allocator debug names and telemetry are not actionable

- Problem: allocator APIs accept `debugName`, but allocation records do not preserve it and reporting is limited to total/peak/count.
- Evidence: allocator implementations ignore debug names; no domain-level memory report ties allocations to asset, system, frame, or resource owner.
- Risk: memory spikes and OOM failures will not point to an owner.
- Required direction: add tagged allocation accounting, domain reports, and leak/peak diagnostics before relying on memory telemetry.

### IG-062 CPU allocator size math has no overflow guard

- Problem: pool and linear allocators compute allocation sizes and offsets with unchecked arithmetic; overflow silently under-allocates or bypasses the capacity check.
- Evidence: `engine/core/memory/pool_allocator.cpp:26` allocates `blockStride_ * maxBlocks` with no overflow check; `engine/core/memory/linear_allocator.cpp:22-25` computes `required = alignedOffset + size + sizeof(kGuardPattern)` then tests `required > capacityBytes_`, so a wrapped `required` passes the check and the subsequent write overruns the buffer.
- Risk: data- or caller-controlled sizes turn into heap corruption / out-of-bounds writes. This is a real latent memory-safety bug, not a v0 design gap.
- Required direction: use checked arithmetic that rejects on overflow before allocating or writing, in all allocator size/offset math.
- Locking gate: unit tests passing near-`SIZE_MAX` sizes that must fail cleanly, run under ASan/UBSan (IG-068).

### IG-063 Pool and linear allocators have no thread-safety contract

- Problem: `DefaultAllocator` is mutex-guarded, but `PoolAllocator` and `LinearAllocator` mutate their free list / offset with no synchronization and no documented single-thread ownership.
- Evidence: `pool_allocator.cpp:51-63` and `linear_allocator.cpp:21-33` mutate `freeList_`/`usedBlocks_`/`offsetBytes_` unguarded; the headers state no threading contract while `default_allocator` does lock.
- Risk: the inconsistency (one allocator locks, the others do not) invites silent data races when these back per-system or frame storage shared across threads.
- Required direction: state each allocator's threading contract explicitly; either make them internally synchronized or assert/own a single thread.
- Locking gate: documented contract plus a TSan test, or a thread-affinity assertion.

## P3 - Rendering Industrialization

### IG-011 Frame graph is still v0 execution, not a compiler

- Problem: current frame graph path is not yet a full resource lifetime/barrier/aliasing compiler.
- Evidence: architecture docs mark full compiler behavior as planned; rendering code still owns many explicit transitions/copies.
- Risk: adding complex passes may hardcode synchronization instead of centralizing hazards.
- Required direction: do not add aliasing or complex multi-pass behavior until frame graph compile phases and hazard model are real.

### IG-012 Descriptor and bindless path is still v0

- Problem: descriptor pools/layouts are usable but not yet a scalable descriptor allocator/bindless system.
- Evidence: descriptor/bindless work is documented as planned; material cache manually allocates descriptor sets.
- Risk: ad hoc pool growth or per-feature descriptors will fragment the render architecture.
- Required direction: define descriptor ownership, transient vs persistent descriptors, pool growth/reset, and bindless residency.

### IG-013 Upload path is synchronous v0

- Problem: GPU uploads use immediate staging buffers and synchronous copy behavior.
- Evidence: `GPUResourceBridge` creates staging buffers per upload and destroys them after copy.
- Risk: streaming and async resource loading will inherit blocking upload semantics.
- Required direction: add staging ring, upload queue ownership, fence/timeline retirement, and `WaitingForGpuUpload` resource state.

### IG-014 Pipeline/shader contracts are not industrial yet

- Problem: shader reflection, descriptor layout ownership, pipeline cache keys, and driver/device compatibility rules are not complete.
- Evidence: architecture docs contain planned pipeline cache and descriptor reflection modules.
- Risk: pipeline/material features can hardcode layouts and make cache invalidation impossible.
- Required direction: shader reflection should own descriptor/push constant contracts; pipeline cache must be versioned and device-aware.

### IG-028 Descriptor set updates lack layout contract validation

- Problem: descriptor set allocation/update paths do not retain enough layout metadata to validate write binding/type compatibility before Vulkan update.
- Evidence: descriptor set entries track set/generation/in-use state; `DescriptorWrite` does not carry an explicit layout contract.
- Risk: invalid binding/type mistakes depend on Vulkan validation or late GPU behavior instead of failing in the RHI contract.
- Required direction: descriptor set ownership must retain layout metadata and validate binding existence, descriptor type, array count, and layout compatibility.

### IG-029 FrameGraph declarations are descriptive only

- Problem: builder read/write declarations are recorded but do not produce dependency ordering, barriers, layout transitions, or hazard validation.
- Evidence: `FrameGraphBuilder` stores reads/writes; `Compile` validates names/callbacks/basic attachment handles; `Execute` runs declaration order.
- Risk: render passes can assume the graph is protecting hazards when correctness still depends on pass-local hand-written barriers.
- Required direction: production multi-pass rendering must not rely on FrameGraph declarations until compiler-owned hazard/barrier phases exist.

### IG-043 RHI handle generation lacks long-running stale-handle policy

- Problem: RHI handles use index plus `uint32_t` generation, with free-list reuse and no wrap/epoch strategy.
- Evidence: Vulkan create/destroy paths increment generation when recycling buffer/texture/sampler entries.
- Risk: long-running editor sessions, streaming, or hot reload can eventually make stale handles alias live resources.
- Required direction: define generation wrap behavior, epoch width, stale-handle guarantees, and stress tests for high-churn resource lifetimes.

### IG-044 Shutdown relies on no-fail `WaitIdle` assumptions

- Problem: shutdown paths call `WaitIdle`, but device wait failures are not surfaced through an explicit drain/shutdown contract.
- Evidence: Vulkan device teardown and application shutdown call `WaitIdle` before destroying render services.
- Risk: device-lost or driver failure during shutdown can be invisible, while destructors stay best-effort.
- Required direction: add an explicit `Result`-returning drain/shutdown path; keep destructors no-throw and diagnostic-only.

### IG-045 Descriptor allocation is fixed-capacity v0

- Problem: descriptor allocation still uses a fixed single-pool style capacity.
- Evidence: Vulkan descriptor code defines v0 limits for sets/uniform buffers/samplers and lazily owns a single pool.
- Risk: scene/material growth can hit capacity or force ad hoc pool workarounds.
- Required direction: introduce growable descriptor pool ownership, reset/reuse policy, and retirement-aware descriptor lifetime.

### IG-046 Rendering tests miss lifecycle stress coverage

- Problem: rendering tests mostly clean up after `WaitIdle` and do not stress in-flight destruction, descriptor churn, or generation reuse.
- Evidence: GPU integration tests use idle-before-cleanup patterns; unit tests cover only narrow handle lookup cases.
- Risk: tests can normalize a "just WaitIdle" mental model and miss real frame-lifetime bugs.
- Required direction: add lifecycle stress tests for no-idle teardown boundaries, in-flight retirement, descriptor churn, and stale-handle rejection.

### IG-064 Swapchain treats SUBOPTIMAL as out-of-date

- Problem: acquire/present collapse `VK_SUBOPTIMAL_KHR` into the `VK_ERROR_OUT_OF_DATE_KHR` recreate-and-skip path.
- Evidence: `engine/rendering/vulkan/vk_swapchain.cpp` acquire/present treat both results identically, forcing recreation and skipping the frame.
- Risk: a still-usable swapchain (for example, a window moved between monitors) causes an unnecessary recreate and a visible hitch instead of presenting the current frame.
- Required direction: present the current frame on SUBOPTIMAL and defer recreation to the next frame boundary; reserve immediate recreate for OUT_OF_DATE.
- Locking gate: documented handling; where testable, a resize/headless test asserting no frame is dropped on SUBOPTIMAL.

### IG-065 Present-mode fallback assumes IMMEDIATE is available

- Problem: present-mode selection falls back to `VK_PRESENT_MODE_IMMEDIATE_KHR` as a last resort, but only FIFO is guaranteed by the Vulkan spec.
- Evidence: `engine/rendering/vulkan/vk_swapchain.cpp:43-76` returns IMMEDIATE after the FIFO check instead of always landing on the guaranteed FIFO.
- Risk: on a device that does not expose IMMEDIATE, swapchain creation fails on the fallback path.
- Required direction: the final fallback must be FIFO (guaranteed present); IMMEDIATE/MAILBOX only when actually advertised.
- Locking gate: a unit test over a present-mode list lacking IMMEDIATE that asserts FIFO is chosen.

### IG-066 Swapchain image count and frames-in-flight are unreconciled

- Problem: the swapchain image count is chosen independently of `maxFramesInFlight`, with no reconciliation of per-frame vs per-image sync objects.
- Evidence: `engine/rendering/vulkan/vk_swapchain.cpp:220-225` clamps image count to surface caps without relating it to the frames-in-flight used for command pools/fences/semaphores.
- Risk: a platform returning fewer images than frames-in-flight (or vice versa) can mismatch per-image semaphores against per-frame resources.
- Required direction: reconcile image count and frames-in-flight explicitly; size per-image and per-frame sync objects from the reconciled counts.
- Locking gate: an assertion/test covering an image-count vs frames-in-flight mismatch.

## P4 - Execution, Policy, And Tooling

### IG-015 ECS scheduling is still sequential v0

- Problem: ECS has `World`, systems, and ECB, but no JobSystem-backed scheduler DAG or access metadata.
- Evidence: `System::OnUpdate` has no read/write declarations; scene systems already mutate `World` directly through component add/remove paths.
- Risk: systems may grow implicit order and unsafe mutations before access metadata exists.
- Required direction: define stage/access metadata, scheduler DAG, sync points, ECB merge/playback policy, and thread ownership.

### IG-023 ECB playback swallows command errors

- Problem: ECB commands call world mutations and discard `Result` values during playback.
- Evidence: `engine/ecs/ecb.cpp` ignores `DestroyEntity` results; `engine/ecs/ecb.h` ignores `AddComponent` and `RemoveComponent` results inside queued lambdas.
- Risk: deferred structural changes can fail silently, hiding ordering bugs and invalid handles once systems execute through ECB.
- Required direction: ECB playback needs an explicit error aggregation/reporting policy and deterministic command failure behavior.

### IG-030 SceneWorld facade swallows structural mutation failures

- Problem: `SceneWorld` public operations often call ECS structural mutations and discard returned `Result` values.
- Evidence: entity creation, cascade destroy, parent/name/tag component creation, and dirty marker paths use `(void)` on ECS mutation results.
- Risk: scene operations can report success while hierarchy, tag index, dirty state, or ECS storage is incomplete.
- Required direction: public scene operations must propagate ECS errors or prove the ignored operation cannot fail under local invariants.

### IG-031 Serialization schema evolution is additive-only

- Problem: reflected binary schema is order/offset based and currently supports only simple additive evolution.
- Evidence: reflection metadata uses property offsets/order; reader iterates current properties and skips only fields newer than stored schema version.
- Risk: rename, delete, type change, reorder, or non-tail insertion can break long-lived scene/prefab/save data.
- Required direction: define field identity, migration hooks, and allowed schema changes before relying on reflected components for durable formats.

### IG-032 BinaryWriter finalization errors are out-of-band

- Problem: `EndDocument()` returns bytes while finalization failures are represented through a side-channel last error.
- Evidence: `BinaryWriter::EndDocument` can return an empty vector after setting last error; scene serialization currently consumes returned sections without a `Result` boundary.
- Risk: scene save can accept a failed finalization as a valid empty section or defer the failure until load.
- Required direction: finalization should return `Result<vector<byte>>`, or every caller must consume and propagate the writer's final error before accepting bytes.

### IG-016 Error and policy handling needs severity discipline

- Problem: many operations use `Result<T>`, but policy boundaries between recoverable error, assert, and fatal are not consistently high-level.
- Evidence: allocators call `Fatal` on exhaustion; many runtime APIs return `Result`; tests use plain `assert`.
- Risk: production/runtime/editor/tooling may disagree on what fails loudly, recovers, or aborts.
- Required direction: document and enforce per-layer failure policy, especially memory, resource, GPU, and tool IO.

### IG-017 Observability is too thin for industrial debugging

- Problem: logging and profiling exist, but there is no unified debug marker, resource naming, memory report, or asset/load trace story.
- Evidence: Vulkan debug naming is best-effort; allocator debug names are accepted but not used broadly.
- Risk: failures will be hard to diagnose once assets, rendering, and editor workflows interact.
- Required direction: add structured diagnostics for resource loads, GPU objects, memory domains, frame graph passes, and tool imports.

### IG-018 CI gates are improving but still incomplete

- Problem: ArchMap generated outputs are now gated, but Windows/MSVC, clang-cl, GPU/window, golden image, and performance gates are not default CI.
- Evidence: `.github/workflows/ci.yml` runs Ubuntu GCC/Clang and ArchMap; `testing-gates.md` marks GPU/window/golden/perf as optional/planned.
- Risk: portability and rendering correctness can drift between local and CI.
- Required direction: add gates only when their environment is reliable; do not treat skipped GPU tests or benchmark output as correctness.

### IG-047 Importer transaction commit is not durable or recoverable

- Problem: importer writes temporary files and renames them, but there is no durable fsync/parent-directory policy or persistent transaction journal.
- Evidence: asset importer writes `.tmp` payloads, then finalizes mesh/sidecar/manifest/asset database outputs in sequence; rollback only exists in current process state.
- Risk: crash, kill, power loss, or disk failure can leave mixed manifest/output/database state that the next run cannot safely classify.
- Required direction: define transaction durability and recovery semantics: journal planned writes, detect incomplete commits, and resume/rollback or emit structured recovery diagnostics.

### IG-048 Importer no-replace semantics are platform-fragile

- Problem: importer `MoveFileNoReplace` behavior relies on true no-replace on Windows, but POSIX rename semantics can replace existing targets unless guarded by a race-prone precheck.
- Evidence: Windows uses `MoveFileExW`; non-Windows uses filesystem rename plus existence checks.
- Risk: concurrent import or TOCTOU can overwrite a final/backup file and violate force-overwrite policy.
- Required direction: introduce a platform-safe commit primitive with real no-replace semantics or documented fallback behavior.

### IG-049 VFS read fallback hides higher-priority read failures

- Problem: VFS read paths can continue to lower-priority mounts after open/read/tell failures.
- Evidence: `ReadText` and `ReadBinary` continue scanning mounts after failures; tests mostly cover normal priority fallback.
- Risk: corrupt, unreadable, or partially written high-priority assets can be masked by older lower-priority files.
- Required direction: distinguish not-found fallback from open/read/corruption errors, and require explicit policy to continue after higher-priority failure.

### IG-050 Path normalization policy is incomplete across Windows and Linux

- Problem: importer/database keys normalize paths lexically but do not define platform case semantics or precise traversal component rules.
- Evidence: write-plan collision keys and asset database fallback paths preserve spelling; VFS traversal checks use string-prefix `..` heuristics.
- Risk: Windows case aliases can duplicate assets or bypass collision checks, while legal names can be rejected by overbroad traversal logic.
- Required direction: document and enforce per-platform path identity rules, including case folding where appropriate and component-based containment checks.

### IG-056 Build partitioning and package boundaries are underdeveloped

- Problem: the codebase has many CMake targets, but top-level configure still brings in engine, runtime app, editor app, tools, shaders, and tests together by default.
- Evidence: top-level `CMakeLists.txt` unconditionally adds `engine`, `runtime-app`, `editor-app`, `tools/*`, and `shaders`; only tests and GPU tests have broad options; `DuctConfig.cmake.in` exists but install/export/package rules are not wired.
- Risk: module boundaries can look real in code but remain weak in product builds, agent workflows, CI slices, and downstream game-project consumption.
- Required direction: define build partitions such as engine-core, rendering, tools, editor, runtime, tests, and package/export targets before considering repository splits.

### IG-067 VFS has no enforced concurrency contract

- Problem: the VFS documents itself as not thread-safe but provides no enforcement; mount state is shared mutable.
- Evidence: `engine/core/io/vfs.h:26` states "NOT thread-safe; caller must synchronize"; `vfs.cpp` reads `mounts_` without guards while resolve/read paths mutate transient state.
- Risk: resource loading or tools reaching the VFS from multiple threads race silently on mounts; the contract is comment-only and easy to violate.
- Required direction: either make the VFS internally synchronized for read paths or enforce single-thread ownership with an assertion; close the gap between documented and enforced behavior. Couples to IG-060.
- Locking gate: a thread-affinity assertion or a TSan test over concurrent reads.

## P5 - Verification And Test Industrialization

### IG-033 Tests freeze output-path-based asset identity

- Problem: the test suite currently encodes output path changes as legitimate `AssetId` changes.
- Evidence: `tests/unit/tools/test_asset_database.cpp:70` runs `TestDifferentOutputPathGetsDifferentIds`; `test_asset_database.cpp:186` accepts same source/kind/slot with different output paths.
- Risk: future agents can preserve this test as "correct" and block the identity fix needed by IG-001.
- Required direction: tests should assert source/importer/subasset identity, while output path is mutable artifact metadata.

### IG-034 Tests freeze non-owning resource lookup as expected behavior

- Problem: tests explicitly assert `FindLoaded` does not acquire ownership.
- Evidence: `tests/unit/resource/test_resource_registry.cpp:383` names `TestRegisterLoadedThenFindLoadedNoAddRef`; `test_resource_registry.cpp:445` names `TestFindLoadedNoRefCount`.
- Risk: later ownership fixes can look like regressions even though current behavior allows cached handles to outlive registry ownership.
- Required direction: split tests for non-owning probe vs ownership acquisition, then bind `ResolveRef` to the intended lifetime contract.

### IG-035 ECB tests accept silent deferred-command failure

- Problem: ECB invalid-command behavior is tested as "does not crash" rather than "reports a deterministic failure".
- Evidence: `tests/unit/ecs/test_ecb.cpp:145` tests already-destroyed entity playback; comments at lines 153-155 accept the world error being swallowed.
- Risk: scheduler/ECB bugs can be hidden behind passing tests once deferred structural changes grow.
- Required direction: tests should require an error aggregation/reporting contract before ECB becomes a scheduler boundary.

### IG-036 Test diagnostics rely on plain executable `assert`

- Problem: most unit and integration tests are standalone executables with plain `assert`, not a project test harness with named checks and structured failure messages.
- Evidence: `tests/unit/core/test_allocator.cpp`, `tests/unit/camera/test_camera_system.cpp`, and scene/resource tests contain large assert-only flows; CTest only sees process success/failure.
- Risk: failures are hard to triage, disabled Release asserts can invalidate tests, and broad executable tests hide which contract failed.
- Required direction: introduce a lightweight Duct test harness or macros with named cases, failure messages, and assert behavior independent of build mode.

### IG-037 Persistent-format tests skew toward reject/current roundtrip

- Problem: persistent metadata tests mostly validate current-schema roundtrip or hard rejection, not migration/golden compatibility.
- Evidence: `tests/unit/tools/test_asset_manifest_json.cpp:192` rejects manifest v1; `test_asset_manifest_json.cpp:292` rejects legacy compact AssetIds; schema tests cover additive component evolution but not durable project-file migration.
- Risk: project files, manifests, scene data, and asset databases can become versioned but non-upgradable.
- Required direction: persistent formats need golden fixtures, migration tests, compatibility windows, and explicit unsupported-version diagnostics.

### IG-051 Serialization migration tests are self-generated

- Problem: schema evolution tests create "old" blobs at test runtime using the current writer.
- Evidence: `test_schema_evolution.cpp` manually sets v1 metadata, writes with current `BinaryWriter`, then reads with current reader.
- Risk: writer/header/layout changes move the test fixture forward, so old released data compatibility can break unnoticed.
- Required direction: commit old-version golden blobs and verify old-to-new reads through stable compatibility tests.

### IG-052 Scene serializer tests mostly prove same-build symmetry

- Problem: scene serializer coverage is dominated by save-then-load roundtrips from the current implementation.
- Evidence: scene tests save current data and immediately reload it; malformed/version cases are hand-crafted narrow negatives.
- Risk: internal format drift, field reorder, or older scene file loading can break while same-build roundtrips still pass.
- Required direction: add committed scene golden files and versioned migration tests for long-lived scene/prefab/save data.

### IG-038 Tests use arbitrary numeric `AssetId` values as normal fixtures

- Problem: many tests build `AssetId{hi, lo}` directly instead of using canonical UUID/project identity fixtures.
- Evidence: rendering/resource/scene tests repeatedly use values like `AssetId{1, 0}`, `AssetId{100, 200}`, and helper `MakeId(hi, lo)`.
- Risk: tests train agents to treat ad hoc numeric IDs as acceptable persistent identity, weakening the GUID discipline.
- Required direction: tests that model persisted/project assets should use canonical UUID fixtures; raw numeric IDs should be limited to low-level `AssetId` unit tests.

### IG-039 Temp test isolation is inconsistent

- Problem: some tests use the shared `TempDir` helper, while others construct temp paths manually or with `std::rand`.
- Evidence: `tests/shared/temp_dir.h` provides a collision-resistant helper; `tests/unit/tools/test_manifest_load_and_mount.cpp` uses `std::rand()` in temp path construction.
- Risk: parallel or repeated test runs can collide, leak state, or produce platform-dependent failures.
- Required direction: all filesystem tests should use the shared temp helper or an equivalent scoped fixture with cleanup guarantees.

### IG-053 High-risk tests lack contract labels

- Problem: CTest labels are mostly `unit` or broad `integration;tools`, even for persistence, migration, golden, and asset-identity tests.
- Evidence: schema evolution, type-name stability, asset manifest, importer manifest, and scene serialization tests are not label-separated by risk domain.
- Risk: CI and local agents cannot run targeted contract gates before touching persistence or asset identity code.
- Required direction: add labels such as `contract`, `golden`, `migration`, `persistence`, `asset-identity`, and `regression` to high-risk tests.

### IG-054 Asset-to-frame and importer tests lack deterministic golden outputs

- Problem: asset-to-frame and importer manifest tests often assert counts, non-empty IDs, or mutual consistency rather than exact normalized outputs.
- Evidence: asset-to-frame E2E uses generated GUIDs at runtime; importer manifest tests check non-empty fields and database consistency, not golden manifest/load-plan JSON.
- Risk: identity, dependency ordering, path normalization, and manifest schema output can drift while tests remain green.
- Required direction: use deterministic fixture IDs and golden manifest/load-plan/import outputs for high-level asset pipeline tests.

### IG-055 Importer and VFS failure-path tests are too shallow

- Problem: tests cover force overwrite and basic collisions, but not partial writes, finalization failure, backup restore failure, crash recovery, path aliasing, or read corruption fallback.
- Evidence: importer CLI integration tests exercise happy and overwrite paths; VFS tests cover normal priority fallback.
- Risk: the riskiest tool IO and recovery behavior remains unprotected.
- Required direction: add fault-injection tests for tmp write failure, finalize failure, stale backup/temp recovery, DB-last crash windows, Windows/Linux path aliasing, and VFS corruption/error fallback.

### IG-068 No sanitizer build or CI gate

- Problem: there is no ASan/UBSan/TSan preset or CI job; memory-safety and data-race bugs (IG-060, IG-062, IG-063, IG-067) cannot surface in automated runs.
- Evidence: `CMakePresets.json` and `CMakeLists.txt` define no `-fsanitize` configuration; `.github/workflows/ci.yml` builds plain Debug on Linux GCC/Clang only.
- Risk: the exact class of shortcut bugs this register worries about stays invisible; fixes for them cannot be proven or kept.
- Required direction: add ASan+UBSan (and a TSan variant for the concurrency contracts) Linux presets and a CI job running the unit/integration labels under them.
- Locking gate: the sanitizer CI job is required on PRs touching memory/resource/io.

### IG-069 No coverage measurement or input fuzzing

- Problem: there is no line/branch coverage instrumentation, and binary/scene deserialization, manifest/JSON parsing, and path normalization are exercised only by fixed cases.
- Evidence: no `--coverage`/gcov/lcov configuration in CMake or CI; `tests/` contain no libFuzzer/AFL harness and negative cases are hand-crafted single inputs.
- Risk: untested paths in persistence, identity, and allocator code are invisible, and the untrusted-input surface (malformed/adversarial files and paths) is under-tested precisely where corruption is most damaging.
- Required direction: add an opt-in coverage preset and a non-blocking report focused first on persistence/identity/memory; add fuzz harnesses for `binary_reader`, the scene loader, manifest/JSON parsing, and path normalization, seeded from committed corpora.
- Locking gate: coverage report produced in CI for high-risk modules; fuzz targets build in CI and run a short smoke iteration on PRs.

## Suggested Sweep Order

| Wave | Focus | Stop condition |
|---|---|---|
| 1 | Asset identity, scene persistent identity, runtime handle serialization boundaries | No path/output/runtime handle can become persistent identity. |
| 2 | Resource lifetime, unload/reload, GPU cache invalidation, GPU retirement | Resource and GPU lifetimes have explicit ownership and retirement rules. |
| 3 | Memory allocator policy and GPU memory allocator | CPU/GPU allocations have budgets, tags, reports, and OOM policy. |
| 4 | Frame graph, descriptor/bindless, upload queue, pipeline/shader contracts | Rendering growth goes through central contracts, not per-feature shortcuts. |
| 5 | ECS scheduler, JobSystem, execution policy | Parallel execution has access metadata and sync rules before broad use. |
| 6 | Tool IO, VFS, transaction recovery, and path policy | Asset pipeline writes are recoverable and cross-platform path semantics are explicit. |
| 7 | Build partitions, package exports, and module build gates | Engine areas can build, test, and ship through clear target/package boundaries. |
| 8 | Observability and CI gates | Debugging and verification scale with engine complexity. |
| 9 | Test industrialization and golden/migration coverage | Tests protect intended long-term contracts instead of v0 shortcuts. |

## Next Scan Backlog

- Scene/prefab/save details beyond current serializer.
- Asset importer subasset identity, import settings, dependency graph, and project database behavior.
- Resource unload, hot reload, and async loading assumptions.
- RHI handle generation, descriptor pool exhaustion, and GPU object retirement.
- Allocator integration with containers, ECS storage, resource data, and tools.
- Error policy consistency across runtime, editor, tools, and tests.
- Test harness diagnostics, fixture isolation, persistent-format golden tests, and tests that currently freeze v0 contracts.
- Importer transaction durability, platform no-replace behavior, VFS failure fallback, and Windows/Linux path identity policy.
- Build partition options, install/export packaging, target dependency audits, and downstream game-project consumption flow.
