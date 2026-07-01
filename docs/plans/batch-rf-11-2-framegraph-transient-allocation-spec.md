# Batch RF-11.2 - FrameGraph Transient Allocation, Aliasing, and Residency Hardening Spec

> Status: draft executable spec
> Depends on: RF-11
> Blocks: RF-12
> Scope: FrameGraph transient physical allocation, alias reuse, residency/retirement, memory budget telemetry
> Language: English
>
> Revision note (gap-closure pass): this spec was hardened after verifying the real backend code.
> Three defects in the naive plan were found and are now closed by explicit rules below:
> (1) the Vulkan `memoryCompatibilityMask` intersection trap in cross-resource aliasing,
> (2) the absence of any real aliasing barrier in either backend, and
> (3) the absence of a persistent cross-frame transient pool (per-frame churn is not final product).
> Backend semantics of the compatibility mask must not leak into FrameGraph; a new RHI merge query
> owns that. See "Backend Contract Facts (verified)" and Batch 0.

## Goal And Non-Goals

RF-11.2 turns the explicit conservative FrameGraph aliasing debt into a real implementation plan.
It sits after RF-11 D3D12 resource/draw parity and before RF-12 render asset cook/pack/runtime load.
RF-11.2 is not RF-12, and it must not implement the RF-12 asset cook pipeline, asset identity
database, pack manifests, bundle mounting, source asset migration, or cooked render asset records.

Goals:

- Make FrameGraph own transient texture/buffer physical allocation for live graph resources.
- Allocate transient resources through the existing RHI backing block / placed buffer / placed
  texture seam, never through backend-private allocator objects.
- Replace the current `physicalAliasingEnabled=false` conservative-no-reuse plan with a validated
  alias plan that can reuse compatible physical backing when lifetimes do not overlap.
- Keep the conservative no-reuse mode as an explicit policy only for unsupported or disabled
  physical aliasing, not as final product behavior.
- Add a real RHI aliasing-barrier concept (D3D12 aliasing barrier, Vulkan equivalent) as a
  prerequisite: FrameGraph declares alias hazards, RHI emits the actual barrier. Physical aliasing
  is not allowed to ship until this exists.
- Add an RHI-owned placed-requirement merge query that computes whether a set of resources may share
  one backing block and, if so, the merged backing requirement. Backend-specific `memoryCompatibilityMask`
  semantics (Vulkan hardware type mask vs D3D12 domain/family key) must stay inside RHI; FrameGraph
  must never interpret the mask bits itself.
- Own transient physical backing as a persistent cross-frame pool with per-frame-in-flight recycling,
  so steady-state frames reuse cached backing blocks and placed resource objects instead of
  reallocating them every frame. Per-frame allocate/free churn is an explicitly rejected non-final path.
- Integrate memory budget pressure telemetry into transient allocation decisions and diagnostics.
- Track transient allocations in `duct_gpu_runtime` so split leak reports include FrameGraph
  transient suballocations without mirroring committed RHI resources.
- Prove Vulkan/default and D3D12 paths consume the same FrameGraph/RHI contract for transient
  resource barriers and placed resources, with the backend debug/validation layer enabled and clean.

Non-goals:

- No RF-12 asset cook/pack/runtime mount work.
- No source asset identity, `AssetId`, `ArtifactId`, `.ductmeta`, `PackManifest`, `EnvironmentAsset`,
  or tool/cook schema changes.
- No async compute/copy queue execution unless queue ownership transfer and timeline waits/signals
  are already real. Existing non-empty `FrameGraphQueuePlan::syncPoints` must still fail visibly.
- No native AS build execution or ray tracing renderer. Acceleration-structure resource records may
  remain unsupported at execution if no native AS owner exists, but they must not map to ordinary
  buffers or `Common`.
- No new allocator implementation. VMA/D3D12MA remain backend-private RHI implementation details.
- No production fallback that silently creates committed resources when transient backing allocation
  fails.

## Current Repo Facts

- `docs/plans/batch-rf-09-framegraph-industrialization-spec.md` allowed transient allocation and
  aliasing as a v1 contract while keeping actual physical reuse conservative if allocator semantics
  were not ready.
- `docs/plans/batch-rf-10-gpu-memory-descriptor-upload-residency-spec.md` closed the allocator
  boundary: RHI owns native allocation and exposes backing blocks / placed resources; GPU Runtime
  owns runtime policy, tracking, descriptors, tickets, and transient suballocation diagnostics.
- `docs/plans/batch-rf-11-d3d12-resource-draw-parity-spec.md` records that D3D12 now consumes public
  resource/copy/draw, D3D12MA-backed committed/backing/placed resources, `TransitionResources`, and
  FrameGraph texture/buffer barriers for the current Forward path.
- `docs/plans/batch-rf-12-render-asset-cook-pipeline-spec.md` is about shader/material/mesh/
  environment cook, project asset database, pack/runtime load closure, and identity-domain rules.
  RF-11.2 must not overlap that scope.
- `docs/architecture/01-core/03a-rendering-rhi.md` states FrameGraph currently has lifetime/state/
  barrier/queue/culling/debug/history/AS-scratch contract and conservative alias plan, while real
  GPU allocator/physical aliasing remains a later batch.
- `docs/architecture/01-core/03g-gpu-memory.md` states public RHI has `RhiBackingBlockHandle`,
  backing block desc, placed buffer/texture desc, budget snapshots, and split RHI/GPU Runtime leak
  reports; FrameGraph currently does not allocate real transient resources or alias.
- `docs/architecture/01-core/03h-frame-resources-sync.md` states current GPU progress is a monotonic
  fence bridge, not full multi-queue timeline precision; ordinary resource reuse must use recorded
  GPU progress, not `WaitIdle()`.
- `engine/rendering/frame_graph/frame_graph.h` still documents `FrameGraphBuilder::CreateTexture`
  as descriptor/lifetime validation only: physical allocation is future FrameGraph/GPU allocator work.
- `engine/rendering/frame_graph/frame_graph_compile_plan.h` defines `FrameGraphAliasPlan`,
  `FrameGraphTransientAllocation`, and `FrameGraphResourceRecord` but transient records currently
  carry no physical backing handles.
- `engine/rendering/frame_graph/frame_graph_compile_plan.cpp::AnalyzeAliasPlan()` sets
  `physicalAliasingEnabled = false`, policy
  `conservative-no-reuse: RF-10 owns physical GPU allocator and alias reuse`, and one non-aliasing
  allocation per transient resource. That was acceptable as explicit RF-11 debt, but it is not final
  product behavior.
- `engine/rendering/frame_graph/frame_graph.cpp::ResolveBarrierDesc()` and
  `ExecuteContext::ResolveTexture/ResolveBuffer()` currently fail for transient resources because
  there is no physical texture or buffer handle.
- `engine/rendering/rhi/rhi_device.h` exposes backend-neutral placed-resource requirement queries:
  `RHIDevice::GetPlacedBufferRequirements(const BufferDesc&, GpuMemoryDomain)` and
  `GetPlacedTextureRequirements(const TextureDesc&, GpuMemoryDomain)`. The queries return
  `RhiPlacedResourceRequirements` with resource kind, required allocation size/alignment,
  `memoryCompatibilityMask`, compatible domain, mapping coherency, and budget class. Vulkan derives
  the values from temporary `VkBuffer`/`VkImage` memory requirements; D3D12 derives them from
  `ID3D12Device::GetResourceAllocationInfo`. FrameGraph transient allocation must consume this
  public query rather than reading backend-private allocator state or deriving requirements from
  dimensions/device-limit constants.
- `engine/rendering/rhi/rhi_resource_desc.h` exposes `RhiBackingBlockDesc`,
  `RhiPlacedBufferDesc`, `RhiPlacedTextureDesc`, `RhiPlacedResourceInitialization`, and
  `physicalAliasingEnabled`. Validation rejects physical aliasing with `Uninitialized`.
- `engine/rendering/gpu_runtime/gpu_runtime.h` exposes transient runtime allocation records through
  `GpuAllocationResourceKind::{PlacedTransientBuffer, PlacedTransientTexture}`,
  `GpuAllocationUsage::TransientAliasable`, `GpuAllocationStrategy::BackingBlockPlaced`,
  `GpuAllocationDesc::backingBlock`, `backingOffset`, budget snapshots, pressure diagnostics, and
  transient suballocation leak reports.
- `tests/unit/rendering/test_frame_graph.cpp` currently has
  `TransientAliasPlanIsConservativeUntilGpuAllocatorOwnsReuse`,
  `ExecuteRejectsLiveTransientTextureBarrierWithoutPhysicalResource`, and equivalent transient
  buffer/AS physical-handle failure coverage. These are current debt locks, not final acceptance.
- Existing nearby targets are registered in CMake:
  `duct_test_frame_graph`, `duct_test_rhi_backing`, `duct_test_gpu_runtime`, and
  `duct_test_d3d12_frame_graph_barriers`.

## Backend Contract Facts (verified against code)

These were verified by reading the backends, not the prose docs. They are the reason the gap-closure
rules below exist. If any of these drifts, re-verify before coding.

- `memoryCompatibilityMask` is NOT the same kind of value on both backends:
  - Vulkan sets the real hardware `VkMemoryRequirements.memoryTypeBits` — a multi-bit mask of every
    memory type the resource supports (`vk_resource_manager.cpp` ~329/378).
  - D3D12 no longer hardcodes `0x1`. It computes a synthetic single-bit domain/family key
    `1u << (domain * kD3D12PlacedResourceFamilyCount + family)`, family = buffer:0 / non-RT-DS
    texture:1 / RT-DS texture:2 (`D3D12PlacedResourceCompatibilityMask` + `D3D12PlacedResourceFamily`,
    `d3d12_gpu_allocator.cpp` ~157-181/420-444; called from `d3d12_device.cpp` ~2792/2830).
  - Therefore FrameGraph MUST treat the mask as opaque and per-backend. Interpreting mask bits in the
    upper layer is a cross-backend correctness trap and violates the "no backend-private state in
    FrameGraph" boundary.
- Cross-resource intersection trap (Vulkan): `AllocateBackingBlock` forwards the desc `memoryTypeBits`
  to VMA, which picks ONE concrete memory type inside the mask. `ValidatePlacedCommon` only checks
  `(backing.memoryTypeBits & desc.memoryTypeBits) != 0` (`rhi_resource_desc.h` ~790). A second aliased
  resource whose mask intersects the backing mask but excludes the concrete type actually chosen will
  pass validation yet be bound to an unsupported memory type. The per-resource RHI check is NOT
  sufficient for aliasing; the planner must build the backing block from the AND of all co-aliased
  masks and reject empty-intersection groups.
- No aliasing barrier exists in either backend today. `TransitionResources` emits only
  `D3D12_RESOURCE_BARRIER_TYPE_TRANSITION`/`_UAV` on D3D12 and layout/memory barriers on Vulkan. D3D12
  requires an aliasing barrier between placed resources that share heap memory across their reuse
  boundary; without it, aliased content is corrupt on GPU. This is a hard RHI prerequisite, not a
  FrameGraph-only diagnostic.
- No cross-frame transient pool exists. `ReleaseBackingBlock` calls `vmaFreeMemory` and returns the
  record to a free list (`vk_resource_manager.cpp` ~558); retirement buckets are per-frame-in-flight
  destruction defer only. There is no engine-side ring of reusable transient heaps. The naive plan
  would create fresh `VkImage`/`VkBuffer`/`ID3D12Resource` objects and backing records every frame.
- D3D12 heap-tier safety is currently implicit: because buffer/non-RT-DS/RT-DS get distinct family
  keys, cross-family aliasing AND-collapses to zero and is auto-rejected, which is Tier-1 safe. This
  conservatism is intentional. Relaxing it (e.g. sharing buffer+texture heaps on Tier 2) requires a
  real `D3D12_FEATURE_D3D12_OPTIONS.ResourceHeapTier` query first.
- `mappingCoherency` is derived from `GpuMemoryDomain`, not real memory properties, on both backends;
  its `ExplicitFlushRequired`/`ExplicitInvalidateRequired` values are never produced by the query path.
  Not load-bearing here (transient device-local backing is always `NonMappable`), but do not build new
  logic on those two enum values from the query.

## Architecture Decision

FrameGraph becomes the owner of transient frame resource physicalization, while RHI remains the only
native allocator owner and GPU Runtime remains the runtime tracking/diagnostics owner. A persistent
transient pool, owned by the product/runtime layer that outlives a single frame, holds cached backing
blocks and placed resource objects across frames-in-flight so steady-state frames recycle instead of
reallocating.

Real product path:

```text
Application / Editor frame owner
  -> RenderFrameLifecycle / RenderRuntimeInstance
       -> owns the persistent TransientResourcePool (survives across frames, keyed by alias slot)
  -> ForwardRenderPipelineInstance::BuildFrameGraph
  -> FrameGraph compile (pure CPU, no device)
       -> lifetime (post-cull), culling, barriers, alias compatibility, transient allocation plan
  -> FrameGraph physicalize (explicit, takes device + pool + ledger sink)
       -> pool lookup: reuse cached backing block + placed resource if plan slot matches
       -> on miss/resize/topology change: RHI MergePlacedRequirements -> AllocateBackingBlock
          -> CreatePlacedBuffer / CreatePlacedTexture
       -> transient ledger sink bridged by product owner to GpuRuntime tracking
  -> FrameGraph execute
       -> RHI TransitionResources for placed transient/imported/history resources
       -> RHI aliasing barrier emitted before first use of a reused backing range
       -> pass ExecuteContext resolves declared transient handles
  -> SubmitAndPresent / AbortFrame
  -> transient records return to the pool tagged with submitted GPU progress (not freed)
  -> pool releases underlying backing only on resize/shutdown/eviction, proven by GPU progress
  -> GpuRuntime and RHI leak/budget diagnostics
```

Hard owner boundaries:

- `duct_frame_graph` may depend on `duct_rhi`, but must not expose `GpuRuntime` concrete types in
  its public API and must not grow a hard CMake dependency on `duct_gpu_runtime`.
- FrameGraph defines the transient plan and a narrow physicalization/ledger-sink context in
  backend-neutral terms. The product owner that already has both services, such as RenderRuntime or
  the Forward runtime adapter, bridges that context to `GpuRuntime` tracking.
- The persistent transient pool is owned by the product/runtime layer (the frame lifecycle owner),
  NOT by FrameGraph. FrameGraph is rebuilt per frame and must stay poolless; it receives the pool as
  a physicalization input. The pool holds RHI backing/placed handles and their reuse keys only.
- Backend `memoryCompatibilityMask` semantics stay inside RHI. FrameGraph builds alias groups only
  from backend-neutral desc fields (kind, format, dimensions, usage, samples, domain, initialization
  policy) and asks RHI `MergePlacedRequirements` whether a group may share a backing block. FrameGraph
  never reads or bit-interprets the mask.
- RHI/backends/dispatch must not depend on `duct_frame_graph` or `duct_gpu_runtime`.
- RHI backends allocate native memory through backend-private VMA/D3D12MA wrappers only.
- FrameGraph must not include `engine/rendering/vulkan/**` or `engine/rendering/d3d12/**`.
- GPU Runtime must not allocate native memory directly and must not mirror all committed RHI
  resources. It tracks only transient suballocations and runtime-owned records.
- Render asset identity, Resource layer asset identity, and residency handles remain outside this
  batch. Transient handles are per-frame runtime state and must never become persistent identity.
  The pool's reuse key is derived from resource desc + alias slot, never from asset identity.

State machine (per transient resource within a frame):

```text
Declared
  -> CompiledNoPhysicalResources
  -> Physicalizing
  -> Physicalized            (either PoolReused or FreshlyAllocated)
  -> Executing
  -> Submitted
  -> Retiring
  -> ReturnedToPool          (steady state: backing retained, slot reusable next frame)
       -> EvictedAndReleased (only on resize/shutdown/eviction, proven by GPU progress)

Any state before Submitted
  -> FailedAndRolledBack     (fresh allocations released; pool-reused slots returned intact)

Submitted with device lost
  -> DeviceLostPoisoned      (slot and backing quarantined; not returned to reusable pool)
```

Hard invariants:

- A live transient resource used by a pass must have a valid placed RHI handle before execution
  reaches that pass.
- Alias reuse is legal only when lifetimes (computed AFTER culling) do not overlap, resource
  kind/domain/alignment/format/usage/samples are compatible per RHI merge, and the first use after
  alias acquisition is full overwrite, clear, or explicit discard.
- An alias group's backing block must satisfy EVERY member's placed requirement simultaneously. The
  merged memory compatibility is the intersection of all members' masks; a group whose intersection
  is empty must be rejected and split. The RHI per-resource `& != 0` check is not sufficient and must
  not be relied on as the aliasing safety gate.
- Every reuse of a backing range across resources must emit a real RHI aliasing barrier before the
  first use of the new resource. A compile/debug record alone does not satisfy this invariant.
- Steady-state frames must reuse pooled backing blocks and placed resource objects. Creating a new
  backing block or placed resource for an unchanged transient resource on a subsequent frame is a
  defect, not an acceptable fallback.
- Pooled backing may only be reused for a new frame's resource after the previous occupant's GPU
  progress is retired. A slot must never be handed out while its prior contents are still in flight.
- Budget pressure may choose a stricter alias-reuse packing or reject transient allocation, but must
  not silently disable required passes, bind dummy resources, lower output quality, or switch to
  committed fallback resources.
- Queue sync points remain explicit unsupported execution until async queue scheduling is real.
- Device-lost after submission poisons transient retirement state and the affected pool slots; no
  backing block may be reused unless retirement can be proven.

## Batches

### Batch 0 - RHI Prerequisites: Merge Query And Aliasing Barrier

These two RHI capabilities do not exist today and physical aliasing cannot be correct without them.
They must land first, inside `duct_rhi` and the backends, before FrameGraph tries to alias. Doing
them here keeps backend semantics out of FrameGraph and closes the verified intersection and
missing-barrier traps.

Tasks:

- Add `RHIDevice::MergePlacedRequirements(std::span<const RhiPlacedResourceRequirements>) ->
  Result<RhiMergedBackingRequirement>` (or an equivalent RHI-owned merge). It answers: may these
  resources share one backing block, and if so, what backing size/alignment/compatibility satisfies
  ALL of them simultaneously. The Vulkan implementation intersects hardware `memoryTypeBits` (AND)
  and rejects an empty intersection; the D3D12 implementation requires identical domain/family keys
  and rejects mismatches. FrameGraph consumes only the merged result and never inspects mask bits.
- The merged backing requirement carries the intersected memory compatibility, the max alignment,
  and the max required size, so a single backing block is valid for every member of the group.
- Add a real aliasing-barrier concept to the barrier API. On D3D12 emit
  `D3D12_RESOURCE_BARRIER_TYPE_ALIASING` (before/after resource, or null-before for pool acquisition)
  before the first use of a resource reusing a backing range. On Vulkan emit the equivalent
  layout/undefined + memory dependency that makes reused memory safe. This is a first-class barrier
  kind, not a FrameGraph-only diagnostic string.
- Extend the FrameGraph->RHI barrier submission path so an aliasing barrier can be requested for a
  specific backing range / resource pair without leaking backend types upward.

Acceptance:

- `duct_test_rhi_backing` (or a sibling) proves `MergePlacedRequirements` rejects an empty Vulkan
  mask intersection and mismatched D3D12 family keys, and accepts a compatible group with correct
  merged size/alignment/compatibility.
- A backend test proves an aliasing barrier is actually emitted (D3D12 debug layer clean; Vulkan
  validation clean) when two placed resources share a backing range across a reuse boundary.
- Mock/test devices implement the merge query and aliasing barrier deterministically or return
  explicit unsupported diagnostics; they do not silently no-op the aliasing barrier.

### Batch 1 - Contract And Data Model

Update RHI and FrameGraph public/internal contracts for physical transient allocation without
executing GPU allocation yet.

Tasks:

- RF-11.2 prep has already added the backend-neutral placed-resource requirement queries:
  `RHIDevice::GetPlacedBufferRequirements(const BufferDesc&, GpuMemoryDomain)` and
  `RHIDevice::GetPlacedTextureRequirements(const TextureDesc&, GpuMemoryDomain)`. They return
  public `RhiPlacedResourceRequirements` values containing required allocation size, required
  allocation alignment, memory compatibility mask, resource kind, compatible domain, mapping
  coherency, and budget-class guidance.
- Vulkan and D3D12 requirement queries are implemented from real backend APIs. Mock/test devices
  return deterministic values or explicit unsupported diagnostics; they do not guess production
  alignment from test constants.
- Use these requirements to fill `RhiBackingBlockDesc`, `RhiPlacedBufferDesc`, and
  `RhiPlacedTextureDesc`; do not derive required size/alignment/memory type from texture dimensions
  or generic device limits in FrameGraph.
- Extend `FrameGraphTransientAllocation` with at least: resource, allocation index, backing block
  group/index, offset, size, alignment, resource kind, budget class, compatibility key,
  initialization policy, physical handle fields or resource handle references, alias group, and
  first-use initialization proof.
- Extend `FrameGraphAliasPlan` with mode/policy enum instead of free-form string only:
  conservative no-reuse, alias reuse disabled by capability/budget, and physical aliasing enabled.
- Add a `FrameGraphTransientAllocationDesc` or equivalent internal descriptor that maps
  `FrameGraphResourceRecord` to RHI `TextureDesc`/`BufferDesc`, RHI placed kind, budget class, domain
  `TransientFrame`, and GPU Runtime tracking fields.
- Add explicit compatibility rules over backend-neutral desc fields only: texture vs buffer, format,
  dimensions, usage flags, memory usage/domain, alignment, samples, and initialization policy.
  Memory-type compatibility is NOT decided in FrameGraph: FrameGraph gathers each candidate's
  `RhiPlacedResourceRequirements` and delegates the "can these share a backing block" decision to
  `RHIDevice::MergePlacedRequirements` (Batch 0). The `compatibility key` stored on the allocation is
  an opaque token from RHI, not a FrameGraph-interpreted mask.
- Add debug dump output for alias groups, backing blocks, offsets, physical handles, budget class,
  and rejection reasons.

Acceptance:

- `duct_test_rhi_resource_desc`, `duct_test_rhi_backing`, and backend-focused RHI tests cover the
  new requirement value and reject zero size/alignment/memory type results.
- `duct_test_frame_graph` can assert the new alias plan shape without requiring a live GPU.
- The old conservative test is replaced or renamed to verify disabled-policy diagnostics, not final
  no-reuse behavior.

### Batch 2 - CPU Planner: Packing, Compatibility, And Budget Decisions

Implement CPU-only allocation planning over the post-cull lifetime intervals.

Tasks:

- Compute alias groups from `FrameGraphResourceLifetimeInterval` that reflect the FINAL executed pass
  order. Lifetime intervals must be recomputed after culling; a culled pass must not extend or split
  a resource's interval. State the culling->interval ordering explicitly in the compile pipeline.
- Specify the packing algorithm, do not leave it as "deterministic order": sort transient resources
  by lifetime interval (first-use ascending, then size descending, then handle for stability) and run
  a greedy linear-scan placement that assigns each resource to the first backing range whose current
  occupant's interval has ended and whose RHI merge accepts the union. This is greedy, not optimal;
  record that so a future optimizer can replace it behind the same plan shape.
- Reuse a backing range only when intervals do not overlap AND `RHIDevice::MergePlacedRequirements`
  accepts the combined group (empty Vulkan intersection or mismatched D3D12 family key => split into
  a new backing block, recorded with reason).
- Deterministic packing order and stable tie-breaks so tests are reproducible across runs.
- Add policy knobs in FrameGraph compile/physicalization context: enable/disable aliasing, transient
  budget bytes, and debug-name prefix.
- Consume `GpuRuntime::CaptureMemoryBudgetSnapshot()` or a passed deterministic budget snapshot for
  planning pressure decisions. Treat the snapshot as advisory: it is captured early in the frame and
  may be stale, and DXGI vs VMA budget semantics differ. The authoritative failure is a real RHI
  allocation failure at physicalization, not the snapshot.
- Fail compile/physicalization with diagnostics if required transient bytes exceed the declared
  budget and no valid alias packing can fit.
- Keep imported/history/backbuffer resources outside transient physical allocation.

Acceptance:

- Unit tests cover non-overlapping resources sharing an alias group, overlapping resources not
  sharing, incompatible formats/usages not sharing, RHI-merge-rejected groups splitting with a named
  reason, and out-of-budget failure with named resources.
- A unit test proves a culled pass does not change the alias grouping of the surviving resources
  (post-cull interval correctness).

### Batch 3 - Persistent Transient Pool And Physicalization

Add the persistent cross-frame transient pool and a FrameGraph physicalization step that binds the
plan to real backing blocks and placed resources through that pool.

Tasks:

- Add a `TransientResourcePool` owned by the product/runtime layer (frame lifecycle owner), living
  across frames. It maps a plan slot key (resource desc + alias group identity) to cached
  `RhiBackingBlockHandle` + placed `TextureHandle`/`BufferHandle`, each tagged with the last GPU
  progress that used it. It is NOT owned by FrameGraph and holds no asset identity.
- Add an explicit API such as `FrameGraph::PhysicalizeTransientResources(...)` or a pre-execute call
  that takes `rhi::RHIDevice&`, the `TransientResourcePool&`, a backend-neutral transient ledger
  sink, frame serial/progress context, and policy. Do not hide allocation inside `Compile()` because
  `Compile()` is CPU-only and testable without a device.
- Pool lookup first: for each planned backing block, if a cached slot matches the plan key and its
  prior GPU progress is retired, reuse the existing backing block and placed resource objects. Only
  on miss / resize / topology or budget change do you call RHI to allocate.
- On a miss, size the backing block from `RHIDevice::MergePlacedRequirements` over the group (Batch 0),
  then `RHIDevice::AllocateBackingBlock`, then `CreatePlacedBuffer` / `CreatePlacedTexture` per member.
- Provide a `GpuRuntime` adapter in the product/runtime layer that implements the ledger sink and
  calls `GpuRuntime::TrackAllocation` / retirement APIs. Keep the concrete `GpuRuntime` type out of
  FrameGraph public headers.
- Track each placed transient through `GpuRuntime::TrackAllocation` using
  `GpuAllocationStrategy::BackingBlockPlaced`, `GpuAllocationUsage::TransientAliasable`, and the
  correct `PlacedTransient*` resource kind. Pool reuse re-tracks the same underlying allocation for
  the new frame rather than double-counting it as a new allocation.
- Roll back only freshly-created placed resources, backing blocks, and GPU Runtime records on
  failure; pool slots that were reused (not created this frame) are returned to the pool intact, not
  destroyed.
- Store resulting handles in the FrameGraph execution plan or a separate physicalized plan that
  `ExecuteContext` and barrier resolution can consume.
- Add a retirement path (`FrameGraph::ReleaseTransientResources(...)` / pool return) that, on normal
  submit, RETURNS backing blocks and placed resources to the pool tagged with the submitted
  `GpuRetirementToken` instead of freeing them. The pool frees underlying RHI backing only on
  resize/shutdown/eviction, and only after the tag's GPU progress is retired.

Acceptance:

- `ExecuteContext::ResolveTexture` and `ResolveBuffer` return valid handles for declared transient
  resources after physicalization.
- Executing a live transient texture/buffer pass no longer fails with "requires a physical handle"
  when physicalization succeeded.
- A steady-state test proves that running two consecutive frames with an unchanged graph performs
  zero new `AllocateBackingBlock` / `CreatePlaced*` calls on the second frame (pool reuse), and that
  a resize forces reallocation.
- Failure halfway through physicalization leaves no RHI backing leaks and no GPU Runtime transient
  leak records, and does not corrupt or leak pooled slots that were reused this frame.

### Batch 4 - Aliasing Barrier And Initialization Enforcement

Make physical aliasing safe by construction.

Tasks:

- Require `RhiPlacedResourceInitialization::FullOverwrite`, `Clear`, or `Discard` for any placed
  resource with `physicalAliasingEnabled=true`.
- Derive the initialization policy from first use:
  - color/depth attachment with clear load op may use `Clear`;
  - full buffer/texture write may use `FullOverwrite` only when the plan can prove full coverage;
  - for depth-stencil formats, the coverage/clear proof must cover BOTH depth and stencil aspects;
    a clear/overwrite that only proves the depth aspect does not qualify the resource for aliasing;
  - otherwise require explicit `Discard` policy or reject aliasing for that resource.
- Emit the real RHI aliasing barrier (Batch 0) before the first use of any resource that reuses a
  backing range, in addition to recording the alias hazard in the compile/debug plan. The plan record
  is for diagnostics; the emitted barrier is the correctness mechanism. Neither substitutes for the
  other.
- Add aliasing hazard records to the compile/debug plan so backend failures can point to the alias
  group and resource pair.
- Reject aliasing for partial writes, read-before-write, history resources, imported resources, and
  AS/scratch until native AS ownership and scratch reuse rules are closed.

Acceptance:

- Unit tests prove aliasing is rejected when first use is read or partial/unknown write.
- Unit tests prove clear/full-overwrite/discard initialization is required and visible in the plan,
  including the depth-stencil dual-aspect rule.
- A test proves a real aliasing barrier is emitted (not just recorded) before first use of a reused
  backing range; validated GPU-side by a debug-layer-clean run in Batch 5.
- RHI placed-resource validation errors are propagated with FrameGraph resource names.

### Batch 5 - Product Path Integration

Wire transient allocation into the real Forward product path without backend-specific branches.

Tasks:

- Update Forward/postprocess FrameGraph usage where live transient color/depth/intermediate buffers
  currently rely on imported/backed resources or fail without physical handles.
- Keep Forward and postprocess code backend-neutral; no `if backend == D3D12` upper-layer branch.
- Make frame lifecycle submit/abort decide whether transient allocations retire with submitted GPU
  progress or roll back as never-submitted allocations.
- Ensure debug dump/artifacts include transient allocation plan and budget diagnostics on failure.

Acceptance:

- Existing Forward transparency and D3D12 FrameGraph barrier gates still pass.
- A new or extended GPU test proves ALIASING correctness, not just a single physical handle: two
  transient resources with non-overlapping lifetimes share one backing block, the second acquires the
  range after the first, and a real aliasing barrier is emitted before its first use. A single
  non-aliased placed resource does not satisfy this gate because it never exercises the hazard.
- The GPU gate runs with the backend debug/validation layer enabled (D3D12 debug layer / Vulkan
  validation) and must be clean: a missing or misordered aliasing barrier has to fail the test. A
  green run without the validation layer does not count.
- The steady-state pool-reuse gate (Batch 3) runs on the real product path: two identical frames,
  zero reallocation on the second.

### Batch 6 - Diagnostics, Leak Reports, And Documentation Sync

Close observability and active docs after implementation.

Tasks:

- Add transient allocation details to `FrameGraphDebugDump`.
- Add pressure diagnostics for transient budget exceeded, aliasing disabled by incompatibility,
  RHI allocation failure, placed-resource validation failure, and device-lost poison.
- Ensure `GpuRuntime::CaptureLeakReport()` reports transient suballocations and they disappear after
  retirement.
- Ensure `RHIDevice::CaptureResourceLeakReport()` reports backing block leaks independently.
- Update architecture docs only after implementation changes are real:
  `docs/architecture/01-core/03a-rendering-rhi.md`,
  `docs/architecture/01-core/03g-gpu-memory.md`,
  `docs/architecture/01-core/03h-frame-resources-sync.md`, and
  `docs/architecture/CODEBASE_REALITY.md`.
- Do not hand-edit generated archmap outputs.

Acceptance:

- Debug dump can explain why two resources did or did not alias.
- Leak reports are clean after successful submit/retire and after failed physicalization rollback.

## Concrete File Targets

Primary implementation targets:

- `engine/rendering/frame_graph/frame_graph_compile_plan.h`
- `engine/rendering/frame_graph/frame_graph_compile_plan.cpp`
- `engine/rendering/frame_graph/frame_graph.h`
- `engine/rendering/frame_graph/frame_graph.cpp`
- `engine/rendering/frame_graph/CMakeLists.txt`

Expected supporting targets:

- `engine/rendering/render_runtime/**` or the current Forward runtime adapter if it is the real
  owner that holds both FrameGraph and GpuRuntime for product execution, and the new owner of the
  persistent `TransientResourcePool`
- `engine/rendering/gpu_runtime/gpu_runtime.h`
- `engine/rendering/gpu_runtime/gpu_runtime.cpp`
- `engine/rendering/gpu_runtime/gpu_runtime_diagnostics.cpp`
- `engine/rendering/gpu_runtime/gpu_runtime_internal.h`
- `engine/rendering/rhi/rhi_device.h` (new `MergePlacedRequirements`, aliasing-barrier request seam)
- `engine/rendering/rhi/rhi_resource_desc.h` (new `RhiMergedBackingRequirement`)
- `engine/rendering/rhi/rhi_rendering.h` or the barrier header (new aliasing barrier kind)
- `engine/rendering/vulkan/**` (merge intersection, `vmaCreateAliasingImage2`/buffer aliasing barrier)
- `engine/rendering/d3d12/**` (family-key merge, `D3D12_RESOURCE_BARRIER_TYPE_ALIASING`)
- `engine/rendering/rhi/rhi_gpu_diagnostics.h`
- `tests/shared/rendering/mock_rhi_device.h` (mock merge query + aliasing barrier)
- `tests/unit/rendering/test_frame_graph.cpp`
- `tests/unit/rendering/test_rhi_resource_desc.cpp`
- `tests/unit/rendering/test_rhi_backing.cpp`
- `tests/unit/rendering/test_gpu_runtime_targets.cpp`
- `tests/integration/rendering/test_d3d12_frame_graph_barriers.cpp`
- new focused tests under `tests/unit/rendering/` or `tests/integration/rendering/` only if existing
  files would become too broad (a transient-pool reuse test and an aliasing-barrier GPU test are the
  likely new ones).
- `tests/unit/rendering/CMakeLists.txt`
- `tests/integration/rendering/CMakeLists.txt`

Architecture/docs targets after code is real:

- `docs/architecture/01-core/03a-rendering-rhi.md`
- `docs/architecture/01-core/03g-gpu-memory.md`
- `docs/architecture/01-core/03h-frame-resources-sync.md`
- `docs/architecture/CODEBASE_REALITY.md`

Out of scope:

- `docs/plans/batch-rf-12-render-asset-cook-pipeline-spec.md`
- `tools/asset_importer/**`
- `tools/asset_database/**`
- `tools/asset_manifest_io/**`
- new `tools/cook/**` or `tools/pack/**`
- asset identity/resource schema files unless a later RF-12 task explicitly owns them.

## Error Handling / No Silent Fallback Contract

- All fallible public or cross-module operations return `duct::Result<T>` / `Result<void>`.
- Allocation failure must name the FrameGraph resource, requested bytes, alignment, domain, budget
  class, and backend/RHI diagnostic message.
- Budget pressure must return diagnostics or explicit policy results; it must not silently lower
  resolution, cull required passes, bind default resources, or switch to committed fallback resources.
- Alias rejection must record the concrete reason: overlapping lifetime, incompatible kind, format,
  usage, alignment, empty memory-compatibility intersection (from `MergePlacedRequirements`), missing
  initialization proof, imported/history resource, queue hazard, or unsupported AS/scratch
  physicalization.
- Memory-compatibility for an alias group is decided only by `RHIDevice::MergePlacedRequirements`.
  FrameGraph must not approve a group on the basis of a per-resource `mask & mask != 0` test; the
  Vulkan intersection trap makes that unsound.
- A real aliasing barrier must be emitted before first use of any reused backing range. Omitting it
  because "the plan recorded the hazard" is a defect, not an allowed optimization.
- Physicalization rollback must be all-or-nothing for freshly-created resources. A failed allocation
  must not leave a partially physicalized graph executable, and must not destroy pool slots that were
  only reused (not created) this frame.
- Steady-state frames must reuse pooled transient backing/placed objects. Reallocating an unchanged
  transient resource every frame is a rejected non-final path, not an acceptable simplification.
- Transient allocation records must retire on submitted GPU progress, and pooled slots must not be
  handed to a new frame before their prior GPU progress is retired. `WaitIdle()` is allowed only for
  shutdown/test cleanup, not routine per-frame recycling.
- Device lost after submit must poison affected transient records, backing blocks, and pool slots
  until safe cleanup can be proven.
- Missing RHI placed-resource support, missing `MergePlacedRequirements`, or missing aliasing-barrier
  support is a setup/call-time error with diagnostics, not a hidden committed-resource fallback.
- No VMA, D3D12MA, `VkDeviceMemory`, `ID3D12Heap`, `VmaAllocation`, or `D3D12MA::Allocation` types
  may appear in FrameGraph/GPU Runtime public contracts.

## Tests / Verification

Required CPU/unit coverage:

- `duct_test_frame_graph`
  - alias plan groups non-overlapping compatible transient textures/buffers.
  - overlapping resources do not alias.
  - incompatible format/usage/domain/alignment/memory type does not alias.
  - out-of-budget transient plan fails visibly.
  - transient physicalization fills texture/buffer handles used by `ExecuteContext`.
  - physicalization rollback has no RHI/GPU Runtime leaks.
  - aliasing requires clear/full-overwrite/discard initialization.
  - old conservative no-reuse behavior is tested only as an explicit disabled policy.
- `duct_test_rhi_backing`
  - placed buffer/texture validation still rejects aliasing with `Uninitialized`.
  - placed resource compatibility rules cover any new fields required by FrameGraph.
- `duct_test_gpu_runtime`
  - transient suballocation records include backing block/offset/debug name.
  - transient suballocation leak records clear after retired release.
  - deterministic budget provider drives transient planning pressure.

Required GPU/integration coverage:

- `duct_test_d3d12_frame_graph_barriers`
  - extend or add a sibling target to prove a physicalized transient buffer/texture barrier executes
    through FrameGraph on D3D12.
- Existing Vulkan/default FrameGraph or Forward GPU gate
  - add a transient placed texture path if no current target exercises it.
- Existing Forward product tests
  - keep `duct_test_forward_transparency` and D3D12 Forward gates green; RF-11.2 must not regress
    Forward path behavior.

Verification commands for implementation:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_frame_graph
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_rhi_resource_desc
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_rhi_backing
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_gpu_runtime
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_frame_graph::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_rhi_resource_desc::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_rhi_backing::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_gpu_runtime::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_frame_graph::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_rhi_resource_desc::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_rhi_backing::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_gpu_runtime::"
```

GPU gates:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_d3d12_frame_graph_barriers::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_frame_graph_barriers::"
```

Architecture/hygiene gates if implementation updates architecture docs or CMake target boundaries:

```powershell
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

Docs-only drafting of this RF-11.2 spec requires only `git diff --check` after the file is created.

## Commit Slicing

Recommended implementation commits:

1. Completed by RF-11.2 prep: `feat(rhi): expose placed resource allocation requirements`
2. `feat(frame_graph): define transient physical allocation plan`
3. `feat(frame_graph): add deterministic alias compatibility packing`
4. `feat(frame_graph): physicalize transients through rhi placed resources`
5. `feat(frame_graph): enforce alias initialization and rollback`
6. `feat(rendering): track frame graph transient allocations in gpu runtime`
7. `test(rendering): cover frame graph transient aliasing and leaks`
8. `test(rendering): add gpu transient frame graph barrier gates`
9. `docs(rendering): sync frame graph transient allocation architecture`

Do not merge an intermediate commit that enables aliasing without initialization proof, leak-free
rollback, and explicit diagnostics.

## Stop Conditions / Open Questions

Stop immediately if:

- FrameGraph transient allocation requires including Vulkan/D3D12 backend-private headers.
- RHI placed resource requirement queries cannot be implemented from real Vulkan/D3D12 backend APIs
  or allocator metadata. Stop and solve that RHI prerequisite first; do not guess sizes or use magic
  constants.
- Physical aliasing cannot prove first-use full overwrite, clear, or discard.
- The implementation needs to use committed resources as a hidden fallback after backing block
  allocation fails.
- Transient retirement cannot be tied to a submitted `GpuRetirementToken`.
- Device-lost state after submit cannot prevent unsafe backing reuse.
- Queue aliasing/reuse requires async queue waits/signals that are not implemented.
- AS/scratch physicalization requires native AS ownership that is still absent; keep AS/scratch
  unsupported with explicit diagnostics or split a prerequisite AS batch.
- A required behavior would change public render asset/cook/pack identity semantics; defer that to
  RF-12 and stop RF-11.2.

Open questions to answer from repo evidence before coding:

- Should FrameGraph physicalization be a separate explicit call, or should `RenderFrameLifecycle`
  own it as part of submit preparation? Default plan: keep it explicit and testable, then have
  lifecycle call it.
- What is the first production transient resource set to wire: Forward scene color/depth, tonemap
  intermediate, or a dedicated test-only graph? Default plan: start with a focused test graph, then
  wire the smallest real Forward transient that currently goes through FrameGraph.
