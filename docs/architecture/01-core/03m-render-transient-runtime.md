---
id: render-transient-runtime
layer: 6
title: Render Transient Runtime
status: v0
path: engine/rendering/render_transient_runtime/
group: renderer
cmake_targets: [duct_render_transient_runtime]
depends_on: [core, rendering-rhi, render-core, gpu-runtime]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L6: Render Transient Runtime

## 职责

`duct_render_transient_runtime` is the reusable runtime bridge between the device-free FrameGraph
physicalization plan and real RHI placed resources. It owns no product render policy and no native
allocator object. A concrete render pipeline owns an instance of `TransientResourcePool`, calls
`Physicalize()` after `FrameGraph::Compile()`, passes the returned `Physicalization` into
`FrameGraph::Execute()`, and then closes the frame through explicit submit or abort.

The module exists so application/editor frame drivers never own transient pool state and never talk
directly to GPU Runtime transient ledger records. Application can pass frame-resource context and
GPU retirement tokens through neutral hooks, but the concrete render pipeline remains the pool and
ledger owner. The Application-side `RenderFrameTransaction` owns only orchestration and resource
disposition: after compile it queries `FrameGraph::RequiresTransientPhysicalization()`, rejects a
closed imported-only runtime profile before Execute, and drives exactly one explicit submit or abort
path through the declared neutral service.

## 依赖

- `rendering-rhi`：backing block、placed buffer/texture、requirements query 和 GPU retirement token。
- `frame_graph`：`PhysicalizationPlan`、resource handles、alias barriers 和 execution
  physicalization table。
- `gpu-runtime`：runtime-only transient ledger records and leak accounting.
- `render-core`：frame lifecycle retirement observation.

## 模块划分

| 文件 | 职责 |
|---|---|
| `transient_resource_pool.h/.cpp` | Frame-slot reuse, cached RHI backing/placements, and the single cross-slot Bake scratch workspace. |
| `frame_graph_physicalize.h/.cpp` | Transactional physicalization from plan to real RHI handles, with rollback on failure. |
| `gpu_runtime_ledger_sink.h/.cpp` | Narrow ledger sink that records transient allocations in `gpu_runtime::Runtime` and binds them to retirement tokens. |

## 接口

```text
FrameGraph::Compile()
  -> FrameGraph::RequiresTransientPhysicalization()
     -> reject a runtime profile without physicalization before Execute
  -> frame_graph::BuildPhysicalizationPlan(device, compilePlan)
  -> render_transient_runtime::Physicalize(plan, pool, device, ledgerSink, frameResource, rollbackToken)
  -> FrameGraph::Execute(device, commandList, physicalization)
  -> SubmitPhysicalizedFrame(frameResource, gpuToken)
     or AbortPhysicalizedFrame(frameResource, completedToken)
  -> FrameLifecycle observes GPU retirement
  -> TransientResourcePool returns submitted entries to cached-retired state
```

`Physicalize()` is a local transaction and requires a valid already-completed rollback token from
the frame driver before any transient resources are tracked. Outside an active RHI presentation
batch, newly created backing/placed resources are destroyed on failure and reused cached entries are
restored to the pool. A concrete pipeline physicalizing inside an active presentation batch must
enable deferred RHI release: incompatible retired entries and failed fresh allocations transfer to
the pool's queued-release ownership, then the pipeline flushes that queue after the batch submits or
aborts. Ledger failures remain explicit. Successful physicalization produces the exact buffer/texture
handles consumed by `FrameGraph::Execute()`. A cached placed resource also carries the physical RHI
state reached by its last successfully submitted use. Physicalization exposes that state as the
resource's physical initial state for the next execution; the logical transient contents remain
undefined, but FrameGraph replaces the first barrier's `Undefined` source with the cached physical
state. The pool stages a new final state during physicalization and commits it only after successful
submission, so an unsubmitted abort never advances the reusable-state contract. The graph itself
stores no hidden mutable cross-frame state.
The strict default still requires explicit slot release; active/submitted entries are never replaced.

`TransientResourcePool` has a strict slot state machine. Retirement notifications only transition
`SubmittedPending -> CachedRetired`. A notification for `ActiveFresh` or `ActiveReused` means the
frame was never submitted but someone attempted to retire the slot; the entry is poisoned and must
not be reused. Submitted-failure paths that have a valid submitted GPU progress token must leave the
pool pending (or device-lost/poisoned) until the real GPU boundary is known.

## 设计决策

| 决策 | 理由 |
|---|---|
| Keep compile device-free | `FrameGraph::Compile()` still produces deterministic lifetime/barrier/alias metadata without reading device limits or allocating GPU resources. |
| Pool is owned by the concrete pipeline | Pool reuse policy is tied to the pipeline's frame lifecycle and frame-resource count. Application only drives the neutral hook and must not own render-domain transient resources. |
| Reuse key includes full placed-resource signature | Reuse requires the same resource kind, memory usage, compatibility mask, placement alignment and canonical texture/buffer descriptor, including creation-time optimized clear metadata. Size-only reuse is forbidden. |
| Submit and abort are explicit states | Submitted entries require a valid GPU retirement token before reuse. Abort destroys only resources created for the unsubmitted transaction and preserves reused cached entries. |
| Logical contents and physical state are distinct | A reused transient still has undefined logical contents, while its placed RHI handle begins in the last submitted physical state. The pool hands that state to FrameGraph rather than asking a backend to ignore a mismatched barrier. |
| Rollback token is supplied by the frame driver | RHI completed tokens may be unavailable while a frame is in progress. The product driver obtains a valid completed token before `Device::BeginFrame()` and passes it through the render-runtime physicalization hook. |
| Active-batch cleanup transfers ownership | `Physicalize()` must not call backend `Destroy*` / `ReleaseBackingBlock` while the presentation batch is active. Forward queues incompatible or failed fresh groups with their creation-time rollback token and releases them from `EndFrame()` only after submit/abort closed the batch. |
| Active retirement poisons instead of recycling | `ActiveFresh` / `ActiveReused` resources have no submitted GPU progress token. Treating a lifecycle retirement notification as proof of completion would silently reuse unsafe GPU memory. |
| AS build workspace is transient; AS results are not | `CreateScratchBuffer` supplies a device-addressable placed buffer. Only its first use as a build's scratch operand establishes discardable contents; consecutive builds still synchronize access. The planner first tries free space in the frame's packed layout without growing it. If it does not fit, the same pool places a single workspace sized for the Bake session's largest build and lends it across frame slots after native retirement. Ending or cancelling the lease releases it once the last build retires. |
| Persistent AS results and unsupported operations | The Bake session owns BLAS/TLAS results and imports them; graph-created transient AS results and dynamic AS update/refit are not supported. TLAS instance input is independently tracked host-visible build input, allocated and encoded only when the TLAS build is prepared. |
| Capability is closed before the frame loop | Product render-path creation selects a typed runtime service profile. The frame transaction never probes `IRenderPath`; the compiled graph is checked against that profile before Execute. |
| Outer cleanup is phase-driven | The Application transaction decides whether a never-submitted phase must abort RHI, transient resources, and early/prepared lifecycle state. This module remains the transient pool/ledger owner and implements the requested physicalized submit or abort operation. |

`TransientBudgetInput::transientBudgetBytes == 0` means no dedicated ceiling has been configured;
it does not derive a quota from spare VRAM. Real RHI allocation remains authoritative. Compile-only
DebugDump remains available; when physicalization fails, Forward adds a dump using the actual
PhysicalizationPlan, including device merge rejection reasons. Dead diagnostic containers and
pass indices without producers/consumers have been removed.
