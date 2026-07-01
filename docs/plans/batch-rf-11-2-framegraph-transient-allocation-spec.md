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
- `tests/unit/rendering/test_frame_graph.cpp` currently has these debt-lock tests, exact names:
  `TransientAliasPlanIsConservativeUntilGpuAllocatorOwnsReuse` (asserts
  `physicalAliasingEnabled==false` and one non-aliasing allocation per transient),
  `ExecuteRejectsLiveTransientTextureBarrierWithoutPhysicalResource` (Execute fails, message contains
  "physical texture"), `TransientBufferBarrierFailsExplicitlyWhenPhysicalBackingIsAbsent` (message
  contains "physical buffer handle"), and
  `AccelerationStructureBarrierFailsExplicitlyWhenPhysicalBackingIsAbsent` (message contains
  "physical acceleration-structure handle"). These are current debt locks, not final acceptance, and
  RF-11.2 must convert them into positive coverage or explicit disabled-policy assertions.
- The failure origin is `frame_graph.cpp::ResolveBarrierDesc()` (~110-175) and
  `ExecuteContext::ResolveTexture/ResolveBuffer` (~231-305), which return
  `ErrorCode::InvalidData` when `record->texture/buffer` is not `IsValid()`. Physicalization must
  populate those handles so these paths stop failing.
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
Application / Editor frame owner (product_render_frame_driver.cpp::RenderOneFrame)
  -> works ONLY through abstractions: impl.renderPath_ (RenderPath) and lifecyclePath (RenderFrameLifecycle).
     It must NOT see or dynamic_cast to ForwardRenderPipelineInstance.
  -> RenderFrameLifecycle: owns frame-in-flight slot ring + MarkGpuFenceRetired(slot) timing only
  -> renderPath_->BuildFrameGraph(frameContext)            // Forward pipeline populates the stack FrameGraph
  -> FrameGraph::Compile()                                 // pure CPU, no device
       -> culling, lifetime (post-cull), logical barriers, transient logical descriptors
  -> renderPath_->PhysicalizeFrameGraph(graph, device, frameResourceContext)   // NEUTRAL hook on the interface
       -> the RenderPath impl (Forward) owns the TransientResourcePool and drives:
          -> FrameGraph::BuildPhysicalizationPlan(device, budget)   // device read-only: GetPlaced*Requirements + MergePlacedRequirements
          -> FrameGraph::Physicalize(plan, pool, device, ledgerSink)
               -> pool lookup: reuse cached backing + placed resource if slot key matches and slot retired
               -> on miss/resize/topology change: MergePlacedRequirements -> AllocateBackingBlock
                  -> CreatePlacedBuffer / CreatePlacedTexture
               -> ledger sink bridged by the Forward layer to GpuRuntime tracking
  -> FrameGraph::Execute(device, cmdList, physicalization)  // physicalization passed explicitly
       -> RHI TransitionResources for placed transient/imported/history resources
       -> RHI aliasing barrier (ResourceBarrierKind::Aliasing) emitted before first use of a reused range
       -> pass ExecuteContext resolves declared transient handles
  -> lifecyclePath->SubmitRenderFrame / rhiDevice_->SubmitAndPresent / AbortFrame
  -> renderPath_->SubmitPhysicalizedFrame(frameResourceContext, retirementToken)  // or AbortPhysicalizedFrame
       -> transients return to their pool slot (not freed)
  -> lifecyclePath->RetireRenderFrame -> MarkGpuFenceRetired(slot): pool marks that slot reusable
  -> pool releases underlying backing only on resize/shutdown/eviction, proven by that slot's GPU progress
  -> GpuRuntime and RHI leak/budget diagnostics
```

Hard owner boundaries:

- `duct_frame_graph` may depend on `duct_rhi`, but must not expose `GpuRuntime` concrete types in
  its public API and must not grow a hard CMake dependency on `duct_gpu_runtime`.
- FrameGraph defines the transient plan and a narrow physicalization/ledger-sink context in
  backend-neutral terms. The product owner that already has both services, such as RenderRuntime or
  the Forward runtime adapter, bridges that context to `GpuRuntime` tracking.
- The persistent transient pool is IMPLEMENTED in a small reusable module
  `engine/rendering/render_transient_runtime/` (`duct_render_transient_runtime`, links
  `duct_frame_graph duct_rhi duct_gpu_runtime`) so Deferred/shadow/postprocess/capture pipelines can
  reuse it later. `ForwardRenderPipelineInstance` HOLDS an instance of it (does not inline pool code
  into `traditional_geometry_backend.cpp`). It is NOT owned by FrameGraph and NOT by
  `RenderFrameLifecycle` — see "Resolved Ownership Decision". FrameGraph stays poolless and receives
  the pool as a `Physicalize` input; `RenderFrameLifecycle` supplies only the slot ring and retirement
  timing.
- The Application-layer frame driver must reach physicalization through a NEUTRAL interface on the
  existing render-path/lifecycle abstraction, never by casting to `ForwardRenderPipelineInstance`.
  Define, on the render-path (or a physicalization-provider interface it implements):
  `PhysicalizeFrameGraph(FrameGraph&, rhi::RHIDevice&, const RenderFrameResourceContext&) -> Result<void>`,
  `SubmitPhysicalizedFrame(const RenderFrameResourceContext&, rhi::GpuRetirementToken) -> Result<void>`,
  and `AbortPhysicalizedFrame(const RenderFrameResourceContext&) noexcept -> void`. The Forward path
  implements these and owns the pool behind them. `RenderOneFrame()` only detects and calls the hook,
  preserving the RF-00 render-runtime/pipeline abstraction.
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

## Verified Interface Contract (as of this spec)

These are the real current signatures the implementation binds against, verified from code. Bind to
these exactly; do not invent parallel APIs. Line numbers drift, so re-grep the symbol, not the line.

RHI device (`engine/rendering/rhi/rhi_device.h`, `RHIDevice` is a pure-virtual ABC):

```cpp
[[nodiscard]] virtual auto GetPlacedBufferRequirements(const BufferDesc&, GpuMemoryDomain) const
    -> Result<RhiPlacedResourceRequirements> = 0;
[[nodiscard]] virtual auto GetPlacedTextureRequirements(const TextureDesc&, GpuMemoryDomain) const
    -> Result<RhiPlacedResourceRequirements> = 0;
[[nodiscard]] virtual auto AllocateBackingBlock(const RhiBackingBlockDesc&)
    -> Result<RhiBackingBlockHandle> = 0;
virtual void ReleaseBackingBlock(RhiBackingBlockHandle) noexcept = 0;
[[nodiscard]] virtual auto CreatePlacedBuffer(const RhiPlacedBufferDesc&) -> Result<BufferHandle> = 0;
[[nodiscard]] virtual auto CreatePlacedTexture(const RhiPlacedTextureDesc&) -> Result<TextureHandle> = 0;
virtual void DestroyBuffer(BufferHandle) noexcept = 0;
virtual void DestroyTexture(TextureHandle) noexcept = 0;
[[nodiscard]] virtual auto GetLastSubmittedGpuProgress() const noexcept -> GpuProgressValue = 0;
[[nodiscard]] virtual auto GetCompletedGpuProgress() const noexcept -> GpuProgressValue = 0;
[[nodiscard]] virtual auto IsGpuProgressRetired(GpuProgressValue) const noexcept -> bool = 0;
[[nodiscard]] virtual auto CaptureResourceLeakReport() const -> RhiResourceLeakReport; // default {}
```

Barriers live on the COMMAND LIST, not the device
(`engine/rendering/rhi/rhi_command_list.h`, `rhi_rendering.h`):

```cpp
virtual auto TransitionResources(std::span<const ResourceBarrierDesc>) -> Result<void> = 0;
enum class ResourceBarrierKind : std::uint8_t { Texture, Buffer, AccelerationStructure };
// ResourceBarrierDesc { kind; RenderingAttachmentTarget texture; TextureSubresourceRange textureRange;
//   BufferHandle buffer; AccelerationStructureHandle accelerationStructure; ResourceState before, after;
//   const char* debugName; }
```

The new aliasing barrier (Batch 0) extends this set with ONE chosen design (no "or"):
`ResourceBarrierKind::Aliasing` plus a sibling `ResourceAliasingBarrierDesc`, carried through the same
`TransitionResources` submission path — do NOT reuse the `before`/`after` `ResourceState` fields
(aliasing expresses a memory-reuse hazard, not a state transition) and do NOT add a separate device
method:

```cpp
enum class ResourceBarrierKind : std::uint8_t { Texture, Buffer, AccelerationStructure, Aliasing };
struct ResourceAliasingBarrierDesc {
    RhiBackingBlockHandle backingBlock;
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
    // "before" = the resource whose memory is being vacated (may be invalid on first pool acquisition);
    // "after"  = the resource taking the range. Handles are the placed Texture/Buffer identities.
    RhiAliasedResourceRef before;  // invalid-allowed
    RhiAliasedResourceRef after;
    const char* debugName = nullptr;
};
```

`TransitionResources` either takes a variant batch or a parallel aliasing-barrier span; pick the
variant/sibling-span form that fits the existing signature and state it in Batch 0 — but the
descriptor is `ResourceAliasingBarrierDesc`, decided.

GPU Runtime (`engine/rendering/gpu_runtime/gpu_runtime.h`) — the tracking/budget owner, NOT the device:

```cpp
explicit GpuRuntime(const GpuRuntimeCreateDesc&); // GpuRuntimeCreateDesc { rhi::RHIDevice* device; ...
                                                  //   std::function<rhi::GpuMemoryBudgetSnapshot()> budgetProvider; }
[[nodiscard]] auto TrackAllocation(const GpuAllocationDesc&) -> Result<GpuAllocationHandle>;
[[nodiscard]] auto ReleaseAllocation(GpuAllocationHandle, rhi::GpuRetirementToken) -> Result<void>;
[[nodiscard]] auto CaptureMemoryBudgetSnapshot() const -> rhi::GpuMemoryBudgetSnapshot; // <-- here, not RHIDevice
[[nodiscard]] auto CaptureLeakReport() const -> GpuRuntimeLeakReport; // has .transientSuballocations, .HasLeaks()
// GpuAllocationDesc { size; alignment; domain; GpuAllocationUsage usage; GpuAllocationResourceKind resourceKind;
//   GpuAllocationStrategy allocationStrategy; budgetClass; RhiBackingBlockHandle backingBlock; backingOffset; debugName; }
```

Retirement is a real state machine, mirror it — do not free eagerly:
`ReleaseAllocation(handle, token)` moves a record to `Retiring`; a later `CollectRetired` pass frees it
only once `device->IsGpuProgressRetired(token.progress)` is true, then bumps `handle.generation`
(`gpu_runtime_retirement.cpp` ~92-137; `AllocationRecordState { Free, Live, Retiring }`).
`GpuRetirementToken { GpuQueueClass queue; GpuProgressValue progress; std::uint64_t frameSerial; }`.

The placed-requirement queries below are VERIFIED PRESENT in the current tree (added by commit
`9c12c788 feat(rhi): expose placed resource requirements`, the RF-11.2 prep this spec credits). Do
not plan them as new work or treat them as absent — re-grep `GetPlacedBufferRequirements` before
doubting this. Only `MergePlacedRequirements` and the aliasing barrier are genuinely new (Batch 0).

FrameGraph (`engine/rendering/frame_graph/frame_graph.h`) — CURRENT API:

```cpp
auto Compile() -> Result<void>;                       // pure CPU, no device — KEEP device-free
auto Execute(rhi::RHIDevice&, rhi::RHICommandList&) -> Result<void>;
void Reset();
[[nodiscard]] auto GetCompilePlan() const -> Result<std::reference_wrapper<const FrameGraphCompilePlan>>;
// members: FrameGraphBuilder builder_; FrameGraphCompilePlan compilePlan_; ...
// ExecuteContext { rhi::RHIDevice& device; rhi::RHICommandList& commandList;
//   const FrameGraphCompilePlan& plan; const FrameGraphPassRecord& pass;
//   ResolveTexture(...); ResolveBuffer(...); ResolveAttachmentFinalState(...); }
```

FrameGraph — PLANNED phase split (this batch). `Compile()` MUST stay pure CPU (no device, no budget
query), so the device-dependent planning and allocation are separate explicit steps:

```cpp
// 1. Pure CPU, no device. Culling, lifetime intervals (post-cull), logical state/barrier plan,
//    transient logical descriptors. Testable with no GPU. Produces immutable FrameGraphCompilePlan.
auto Compile() -> Result<void>;

// 2. Device-dependent PLAN ONLY (no GPU resources created). Takes RHIDevice& (for
//    GetPlaced*Requirements + MergePlacedRequirements) and a budget snapshot/policy. Produces a
//    FrameGraphPhysicalizationPlan: alias groups, backing-slot layout, aliasing-barrier hazards.
auto BuildPhysicalizationPlan(rhi::RHIDevice&, const TransientBudgetInput&)
    -> Result<FrameGraphPhysicalizationPlan>;

// 3. Creates/reuses real backing + placed resources through the pool. Produces FrameGraphPhysicalization
//    (resourceHandle -> Texture/BufferHandle table, alias barriers, rollback ledger).
auto Physicalize(const FrameGraphPhysicalizationPlan&, TransientResourcePool&, rhi::RHIDevice&,
                 TransientLedgerSink&) -> Result<FrameGraphPhysicalization>;

// 4. Execute consumes the physicalization explicitly (no hidden mutable state).
auto Execute(rhi::RHIDevice&, rhi::RHICommandList&, const FrameGraphPhysicalization&) -> Result<void>;
```

(Method names are indicative; bind them to the actual symbols added, but preserve the boundary:
Compile device-free, planning device-read-only, Physicalize allocation-only, Execute takes the
physicalization as an explicit argument — no `or`.)

`duct_frame_graph` currently links `duct_core duct_rhi` only (its `CMakeLists.txt`), NOT
`duct_gpu_runtime`. Keep it that way; the pool and GpuRuntime bridge live in the product/runtime layer.

Test mock (`tests/shared/rendering/mock_rhi_device.h`, `class MockDevice final : public RHIDevice`):

- `GetPlacedBufferRequirements`/`GetPlacedTextureRequirements` return a HARDCODED
  `memoryCompatibilityMask = 0x1`. This is the critical test hazard: a naive intersection-trap unit
  test written against today's mock is VACUOUS because every resource reports the same mask. Batch 0
  MUST extend the mock so requirement masks are configurable per resource before any aliasing test can
  be meaningful.
- Failure injection exists: `SetFailNextCreateBuffer(bool)`, `SetFailCreateOnCall(size_t N)`,
  `SetDeviceLimits(RHIDeviceLimits)`. Use `SetFailCreateOnCall(N)` to force mid-physicalization failure
  for rollback/leak tests. Extend equivalently for backing-block and placed-texture failure points.

## Batches

Milestone grouping (for reviewable slices — each milestone is independently shippable and reviewable;
do not land a 5k-line mega-change). The batches below map onto four milestones:

- **RF-11.2A — RHI prerequisites**: Batch 0A (merge query) + Batch 0B (aliasing barrier) + mock
  support + backend smoke. Requirement queries ALREADY exist; not part of this work.
- **RF-11.2B — FrameGraph logical physicalization plan**: Batch 1 (contract/data model) + Batch 2
  (CPU planner). Pure CPU / device-read-only planning; creates no GPU resources.
- **RF-11.2C — Pool + physicalization**: Batch 3 (`TransientResourcePool` + `Physicalize` + GpuRuntime
  ledger + two-frame reuse) + Batch 4 (alias initialization + emitted barriers + rollback).
- **RF-11.2D — Product integration + gates**: Batch 5 (neutral hook wiring, Forward path) + Batch 6
  (diagnostics, GPU aliasing gates with validation-clean, docs sync).

### Batch 0 - RHI Prerequisites: Merge Query And Aliasing Barrier

NOTE ON EXISTING CODE: `GetPlacedBufferRequirements`/`GetPlacedTextureRequirements` and
`RhiPlacedResourceRequirements` ALREADY EXIST (commit `9c12c788`). This batch does NOT re-add them.
The two genuinely new capabilities are the merge query (0A) and the aliasing barrier (0B); both are
absent today (verified) and physical aliasing cannot be correct without them. They land first, inside
`duct_rhi` and the backends, before FrameGraph tries to alias, keeping backend semantics out of
FrameGraph. Split into 0A/0B so each is independently reviewable.

#### Batch 0A - Placed-Requirement Merge Query

Tasks:

- Add `RHIDevice::MergePlacedRequirements(std::span<const RhiPlacedResourceRequirements>)
  -> Result<RhiMergedBackingRequirement>`. It answers: may these resources share one backing block,
  and if so, what backing size/alignment/compatibility satisfies ALL of them simultaneously. The
  Vulkan implementation intersects hardware `memoryTypeBits` (AND) and rejects an empty intersection;
  the D3D12 implementation requires identical domain/family keys and rejects mismatches. FrameGraph
  consumes only the merged result and never inspects mask bits.
- The merged backing requirement carries the intersected memory compatibility, the max alignment,
  and the max required size, so a single backing block is valid for every member of the group.
- Extend `tests/shared/rendering/mock_rhi_device.h` so per-resource requirement masks are
  configurable (today both placed-requirement queries return a hardcoded `memoryCompatibilityMask
  = 0x1`, which makes any intersection-trap test vacuous). Add a deterministic mock implementation of
  the merge query, plus failure injection for `AllocateBackingBlock` and `CreatePlacedTexture`
  mirroring the existing `SetFailCreateOnCall`.

#### Batch 0B - Aliasing Barrier (executable semantics, not a diagnostic string)

Tasks:

- Add `ResourceBarrierKind::Aliasing` + `ResourceAliasingBarrierDesc` (see Verified Interface
  Contract) carried through the existing `TransitionResources` submission path. Do NOT reuse
  `before`/`after` `ResourceState`; do NOT add a separate device method. This is one decided design,
  no `or`.
- D3D12: emit `D3D12_RESOURCE_BARRIER_TYPE_ALIASING` with `pResourceBefore` = the vacating resource
  (nullptr allowed for first pool acquisition) and `pResourceAfter` = the resource taking the range,
  before the first use of the after-resource.
- Vulkan, executable-level (do not stop at "layout/undefined + memory dependency"):
  - image after-resource: `VkImageMemoryBarrier2` with `oldLayout = VK_IMAGE_LAYOUT_UNDEFINED`,
    `srcStage/srcAccess` = the before-resource's last write scope, `dstStage/dstAccess` = the
    after-resource's first-use scope, over the full subresource range.
  - buffer after-resource: `VkBufferMemoryBarrier2` (or a global `VkMemoryBarrier2`) covering the
    before-resource's last write scope -> after-resource's first-use scope on the shared range.
  - if there is no before-resource (fresh slot), still transition the after image from
    `UNDEFINED` with a first-use `dstStage/dstAccess`.
  - queue-family ownership transfer stays UNSUPPORTED: if the alias pair crosses queue families or a
    queue sync point is involved, fail visibly (consistent with the existing `syncPoints` policy).
- Extend the FrameGraph->RHI submission path so an aliasing barrier can be requested for a specific
  backing range / resource pair without leaking backend types upward.
- Extend the mock to record aliasing barriers deterministically (for ordering assertions); it must
  not silently no-op them.

Acceptance:

- (0A) `duct_test_rhi_backing` (or a sibling) proves `MergePlacedRequirements` rejects an empty Vulkan
  mask intersection and mismatched D3D12 family keys, and accepts a compatible group with correct
  merged size/alignment/compatibility. The mock is driven with DIFFERING per-resource masks so the
  rejection path is actually exercised (not `0x1` for everything).
- (0B) A backend test proves an aliasing barrier is actually emitted (D3D12 debug layer clean; Vulkan
  validation clean) when two placed resources share a backing range across a reuse boundary, with the
  before/after scopes wired as specified. The mock records the barrier so an ordering assertion (alias
  barrier precedes the after-resource's first use) can run without a GPU.
- (0B) Crossing a queue family / queue sync point on an alias pair fails visibly rather than emitting
  an unsound barrier.
- Mock/test devices implement the merge query and aliasing barrier deterministically or return
  explicit unsupported diagnostics; they never silently no-op the aliasing barrier.

Debug-layer observability (applies to every GPU gate that exercises aliasing, here and in Batch 5):

- D3D12: clear the `ID3D12InfoQueue` before the test, drain it after; any message of severity
  ERROR or CORRUPTION fails the test.
- Vulkan: install a validation messenger that counts messages; assert the error/warning count is 0
  after the test.
- If the validation/debug layer is UNAVAILABLE on the runner, the aliasing gate FAILS (is not
  skipped) — a green run without validation does not count as coverage.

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
- Extend `FrameGraphTransientAllocation` (LOGICAL plan, no device handles) with: resource, allocation
  index, backing block group/index, offset, size, alignment, resource kind, budget class,
  compatibility key (opaque RHI token), initialization policy, alias group, and first-use
  initialization proof. It carries NO `TextureHandle`/`BufferHandle` — the logical plan stays
  device-free and immutable after `Compile()`. Physical handles live only in the separate
  `FrameGraphPhysicalization` object produced by `Physicalize()` (a `resourceHandle -> Texture/BufferHandle`
  table + alias-barrier list + rollback ledger). This is the decided split, not "handle fields or
  references".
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

- Add a `TransientResourcePool` owned by `ForwardRenderPipelineInstance` (in
  `duct_render_pipeline_forward`, the layer that already holds `RHIDevice*` and `GpuRuntime*` and
  already links both `duct_frame_graph` and `duct_gpu_runtime`) — see "Resolved Ownership Decision".
  It is a per-slot ring of size `maxFramesInFlight` (currently 2). Each slot maps a plan key
  (resource desc canonical form + alias group identity) to cached `RhiBackingBlockHandle` + placed
  `TextureHandle`/`BufferHandle`. It is NOT owned by FrameGraph or `RenderFrameLifecycle`, and holds
  no asset identity.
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
- Store resulting handles in the separate `FrameGraphPhysicalization` object (NOT mutated into the
  immutable `FrameGraphCompilePlan`). `Execute(device, cmdList, physicalization)` takes it as an
  explicit argument; `ExecuteContext` and barrier resolution read handles from it. This is the decided
  storage location, not "execution plan or a separate plan".
- Add a retirement path that, on normal submit, RETURNS backing blocks and placed resources to the
  pool slot instead of freeing them. The pool slot is marked reusable only when
  `RenderFrameLifecycle::MarkGpuFenceRetired(slot)` fires for that slot (the lifecycle is the timing
  authority; the pool subscribes via the existing retirement-waiter callback and does not add a
  `gpu_runtime` dependency into `render_core`). The pool frees underlying RHI backing only on
  resize/shutdown/eviction, and only after that slot's GPU progress is retired. Do not invent a second
  retirement mechanism parallel to the lifecycle slot ring.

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

- Wire the physicalize call into `engine/application/product_render_frame_driver.cpp::RenderOneFrame()`
  between `graph.Compile()` and `graph.Execute()` (~lines 151-160), passing the
  `ForwardRenderPipelineInstance`-owned `TransientResourcePool`, `RHIDevice&`, and the GpuRuntime
  ledger sink.
- Update Forward/postprocess FrameGraph usage where live transient color/depth/intermediate buffers
  currently rely on imported/backed resources or fail without physical handles.
- Keep Forward and postprocess code backend-neutral; no `if backend == D3D12` upper-layer branch.
- Hook pool return to `RenderFrameLifecycle`'s per-slot retirement signal (the `RetireRenderFrame` /
  `MarkGpuFenceRetired` path, ~lines 204/240): on normal submit the slot's transients return to the
  pool and become reusable only when that slot's fence is retired; on abort they roll back as
  never-submitted. Lifecycle stays in `render_core` with no `gpu_runtime` dependency.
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

- `engine/rendering/render_transient_runtime/**` (NEW module `duct_render_transient_runtime`: the
  `TransientResourcePool` implementation; links `duct_frame_graph duct_rhi duct_gpu_runtime`)
- `engine/rendering/pipelines/forward/**` (`ForwardRenderPipelineInstance` holds the pool and
  implements the neutral physicalization hook)
- `engine/application/product_render_frame_driver.cpp` (calls the neutral hook between Compile and
  Execute; no Forward cast)
- `engine/rendering/render_core/**` (`RenderPath`/physicalization-provider interface gains the neutral
  `PhysicalizeFrameGraph`/`SubmitPhysicalizedFrame`/`AbortPhysicalizedFrame` methods; render_core does
  NOT gain a `duct_gpu_runtime` link)
- `engine/rendering/gpu_runtime/gpu_runtime.h`
- `engine/rendering/gpu_runtime/gpu_runtime.cpp`
- `engine/rendering/gpu_runtime/gpu_runtime_diagnostics.cpp`
- `engine/rendering/gpu_runtime/gpu_runtime_internal.h`
- `engine/rendering/rhi/rhi_device.h` (new `MergePlacedRequirements`; requirement queries already exist)
- `engine/rendering/rhi/rhi_resource_desc.h` (new `RhiMergedBackingRequirement`)
- `engine/rendering/rhi/rhi_rendering.h` (new `ResourceBarrierKind::Aliasing` + `ResourceAliasingBarrierDesc`)
- `engine/rendering/rhi/rhi_command_list.h` (aliasing-barrier submission on `TransitionResources` path)
- `engine/rendering/vulkan/**` (merge intersection; `VkImageMemoryBarrier2`/`VkBufferMemoryBarrier2`
  aliasing semantics via the vk command list; `vmaCreateAliasingImage2`/aliasing-buffer binding)
- `engine/rendering/d3d12/**` (family-key merge; `D3D12_RESOURCE_BARRIER_TYPE_ALIASING`)
- `engine/rendering/rhi/rhi_gpu_diagnostics.h`
- `tests/shared/rendering/mock_rhi_device.h` (configurable per-resource masks, mock merge query,
  recorded aliasing barrier, backing/placed failure injection)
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
  - incompatible format/usage/domain/alignment does not alias.
  - a group the RHI merge query rejects (empty Vulkan intersection / mismatched D3D12 family key)
    splits into separate backing blocks with a named reason.
  - lifetime intervals are post-cull: a culled pass does not change surviving resources' alias groups.
  - greedy linear-scan packing is deterministic and stable across runs.
  - out-of-budget transient plan fails visibly.
  - transient physicalization fills texture/buffer handles used by `ExecuteContext`.
  - physicalization rollback has no RHI/GPU Runtime leaks and preserves reused pool slots.
  - steady state: two identical frames reuse pooled backing/placed objects with zero reallocation on
    the second frame; a resize forces reallocation.
  - aliasing requires clear/full-overwrite/discard initialization, including depth-stencil dual-aspect.
  - a real aliasing barrier is emitted (not just recorded) before first use of a reused range.
  - old conservative no-reuse behavior is tested only as an explicit disabled policy.
- `duct_test_rhi_backing` / `duct_test_rhi_resource_desc`
  - placed buffer/texture validation still rejects aliasing with `Uninitialized`.
  - placed resource compatibility rules cover any new fields required by FrameGraph.
  - `MergePlacedRequirements` rejects empty Vulkan mask intersection and mismatched D3D12 family keys,
    and returns correct merged size/alignment/compatibility for a compatible group.
- `duct_test_gpu_runtime`
  - transient suballocation records include backing block/offset/debug name.
  - transient suballocation leak records clear after retired release.
  - pool reuse re-tracks the same underlying allocation instead of double-counting a new one.
  - deterministic budget provider drives transient planning pressure.

Required GPU/integration coverage:

- `duct_test_d3d12_frame_graph_barriers`
  - extend or add a sibling target to prove two transient resources sharing one backing block, with a
    real `D3D12_RESOURCE_BARRIER_TYPE_ALIASING` emitted before the second's first use, execute through
    FrameGraph on D3D12. The D3D12 debug layer must be enabled and clean; a missing/misordered
    aliasing barrier must fail the test.
  - a single non-aliased placed resource is NOT sufficient coverage for this gate.
- Existing Vulkan/default FrameGraph or Forward GPU gate
  - add a transient placed texture aliasing path with Vulkan validation enabled and clean if no
    current target exercises it.
- Existing Forward product tests
  - keep `duct_test_forward_transparency` and D3D12 Forward gates green; RF-11.2 must not regress
    Forward path behavior.

Verification commands for implementation:

Note on the `-R "^duct_test_frame_graph::"` filter form: this repo registers gtest cases via
`gtest_discover_tests` with `TEST_PREFIX "${target}::"` (`cmake/DuctTests.cmake:70`), so real CTest
names are `duct_test_frame_graph::Suite.Case`. The `::` prefix filter is correct and intentional; do
NOT "fix" it to `^duct_test_frame_graph$` — that anchored form matches zero discovered tests and, with
`--no-tests=error`, fails the run.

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

Recommended implementation commits (grouped by milestone):

RF-11.2A — RHI prerequisites:
1. Completed by RF-11.2 prep: `feat(rhi): expose placed resource allocation requirements` (already landed)
2. `feat(rhi): add placed-requirement merge query` (Batch 0A)
3. `feat(rhi): add aliasing resource barrier` (Batch 0B)

RF-11.2B — logical physicalization plan:
4. `feat(frame_graph): define transient physical allocation plan` (device-free logical plan)
5. `feat(frame_graph): add deterministic alias compatibility packing` (post-cull, RHI-merge-gated)

RF-11.2C — pool + physicalization:
6. `feat(rendering): add reusable transient resource pool module`
7. `feat(frame_graph): physicalize transients through rhi placed resources`
8. `feat(frame_graph): enforce alias initialization, barriers, and rollback`
9. `feat(rendering): track frame graph transient allocations in gpu runtime`

RF-11.2D — product integration + gates:
10. `feat(rendering): add neutral frame-graph physicalization hook on render path`
11. `test(rendering): cover frame graph transient aliasing, pool reuse, and leaks`
12. `test(rendering): add gpu transient aliasing barrier gates`
13. `docs(rendering): sync frame graph transient allocation architecture`

Ordering rule: 0A + 0B (merge query + aliasing barrier) must land before any commit that enables
physical aliasing; they close the Vulkan intersection trap and the missing-barrier defect. Do not
merge an intermediate commit that enables aliasing without: the RHI merge query gating compatibility,
a real emitted aliasing barrier, initialization proof, leak-free rollback that preserves reused pool
slots, and explicit diagnostics. The neutral hook (10) must land with — not after — the first product
wiring, so the Application layer never temporarily casts to the Forward type.

## Resolved Ownership Decision (verified against the real frame path)

This was an open question; it is now decided from code, not deferred. The real product frame path is
`engine/application/product_render_frame_driver.cpp::RenderOneFrame()`, which drives
`AppSceneRenderPathAdapter` -> `RenderRuntimeInstance` -> `ForwardRenderPipelineInstance`. Verified
facts that force the decision:

- `FrameGraph` is a per-frame STACK local in `RenderOneFrame()` (~line 125). It is poolless and dies
  each frame. It must not own persistent memory. Confirmed.
- `RenderFrameLifecycle` (`engine/rendering/render_core/render_frame_lifecycle.h`) owns the
  frame-in-flight ring (`slotSerials_`, `slotInUse_`, `activeSlot_`) and the retirement signal
  (`MarkGpuFenceRetired`). But it lives in `duct_render_core`, which links
  `duct_core duct_rhi duct_frame_graph` and NOT `duct_gpu_runtime`, and it touches no `RHIDevice`,
  fence, or `GpuProgress` directly. It is a device-abstracted slot orchestrator.
- `GpuRuntime` is owned by the application and reaches the render path as a `GpuRuntime*` inside
  `ForwardSceneRuntimeContext` on `ForwardRenderPipelineInstance`. Only `duct_render_pipeline_forward`
  links `duct_gpu_runtime` (PRIVATE); `render_runtime` does not.
- Frames in flight = 2 (`kAppSceneFramesInFlight`); slot index = `(serial - 1) % maxFramesInFlight`.
  D3D12 already keeps per-slot command allocators, so a per-slot ring is the established shape.

Decision: DO NOT put the pool in `RenderFrameLifecycle` (it would drag device allocation and a
`gpu_runtime` link into a deliberately device-abstracted orchestrator — a reverse-dependency
violation). Split the responsibility:

- The **pool implementation** lives in a small reusable module
  `engine/rendering/render_transient_runtime/` (new target `duct_render_transient_runtime`, links
  `duct_frame_graph duct_rhi duct_gpu_runtime`). `ForwardRenderPipelineInstance` (in
  `duct_render_pipeline_forward`, which already holds `RHIDevice*` + `GpuRuntime*` and links both
  libs) HOLDS an instance — it does not inline pool code into `traditional_geometry_backend.cpp`.
  Putting the impl in its own module keeps allocation + tracking where they are already legal, adds no
  new cross-library dependency to `render_core`, and lets future Deferred/shadow/capture pipelines
  reuse the exact same pool instead of copying Forward's.
- `RenderFrameLifecycle` remains the **timing authority only**: it owns the slot ring and emits
  begin-slot and `MarkGpuFenceRetired(slot)` signals. The pool subscribes to those signals (via the
  existing retirement-waiter/callback seam, not by taking a `gpu_runtime` dependency into
  render_core). Lifecycle says WHEN a slot is safe to reuse; the pool decides WHAT to recycle.
- The Application frame driver must NOT know the Forward concrete type. It calls a neutral
  physicalization hook on the render-path/lifecycle interface
  (`PhysicalizeFrameGraph` / `SubmitPhysicalizedFrame` / `AbortPhysicalizedFrame`); the Forward path
  implements it and owns the pool behind it. No `dynamic_cast` to `ForwardRenderPipelineInstance` in
  `product_render_frame_driver.cpp`.
- The pool is a per-slot ring of size `maxFramesInFlight`. Reuse key =
  `(resource desc canonical form + alias-group identity + frame-in-flight slot)`. A slot's transients
  are only handed out again after that slot's `MarkGpuFenceRetired` fires, satisfying the
  "no in-flight reuse" invariant without inventing a second retirement mechanism.
- Physicalization is split so `Compile()` stays pure CPU: `BuildPhysicalizationPlan(device, budget)`
  reads device requirements + merge query (no GPU resources), `Physicalize(plan, pool, device, sink)`
  creates/reuses resources, and `Execute(device, cmdList, physicalization)` takes the result
  explicitly. The neutral hook drives these between `graph.Compile()` and `graph.Execute()` in
  `RenderOneFrame()`. Pool return happens on the lifecycle retirement signal for the slot. This
  matches the existing Compile -> (new physicalize) -> Execute -> Submit -> Present -> Retire sequence.

Consequences for the batches: Batch 3's `TransientResourcePool` is a new
`duct_render_transient_runtime` target, HELD BY `ForwardRenderPipelineInstance`, NOT a
`render_core`/lifecycle member and NOT inlined into the Forward backend cpp. Batch 5 adds the neutral
physicalization hook to the render-path interface and wires it into `product_render_frame_driver.cpp`
(no Forward cast), with pool-return on the lifecycle retirement callback. `duct_render_transient_runtime`
is the only new library permitted to link `duct_gpu_runtime`.

## Stop Conditions / Open Questions

Stop immediately if:

- FrameGraph transient allocation requires including Vulkan/D3D12 backend-private headers.
- RHI placed resource requirement queries cannot be implemented from real Vulkan/D3D12 backend APIs
  or allocator metadata. Stop and solve that RHI prerequisite first; do not guess sizes or use magic
  constants.
- `RHIDevice::MergePlacedRequirements` cannot be implemented to soundly decide shared-backing
  compatibility on both backends (Vulkan mask intersection, D3D12 family-key match). Do not fall back
  to a per-resource `mask & mask != 0` test in FrameGraph — that is the known-unsound Vulkan trap.
- A real aliasing barrier cannot be emitted by the RHI on the target backend. Physical aliasing must
  stay disabled (explicit conservative policy) until the barrier exists; do not alias without it.
- Physical aliasing cannot prove first-use full overwrite, clear, or discard (both aspects for
  depth-stencil).
- The persistent transient pool cannot guarantee a slot is only reused after its prior GPU progress
  is retired. Do not hand out an in-flight backing range.
- The implementation needs to use committed resources as a hidden fallback after backing block
  allocation fails, or needs to reallocate transient resources every frame instead of pooling.
- Transient retirement cannot be tied to a submitted `GpuRetirementToken`.
- Device-lost state after submit cannot prevent unsafe backing/pool-slot reuse.
- Queue aliasing/reuse requires async queue waits/signals that are not implemented.
- AS/scratch physicalization requires native AS ownership that is still absent; keep AS/scratch
  unsupported with explicit diagnostics or split a prerequisite AS batch.
- A required behavior would change public render asset/cook/pack identity semantics; defer that to
  RF-12 and stop RF-11.2.

Open questions to answer from repo evidence before coding:

- What is the first production transient resource set to wire: Forward scene color/depth, tonemap
  intermediate, or a dedicated test-only graph? Default plan: start with a focused test graph, then
  wire the smallest real Forward transient that currently goes through FrameGraph.
- Does the pool evict on a fixed budget or only on resize/topology change? Default plan: evict only on
  resize/topology/budget-pressure change first; add LRU eviction later behind the same pool API.

(Resolved and moved to "Resolved Ownership Decision": where the pool lives, and whether
physicalization is an explicit call. Do not re-open these without new repo evidence.)
