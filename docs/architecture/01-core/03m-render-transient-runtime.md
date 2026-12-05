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

`duct_render_transient_runtime` turns a compiled frame’s physical placement plan into real RHI handles. Graph compilation is device-free; the placement planner queries the device for memory requirements. A concrete render pipeline owns the pool and its ledger sink. It physicalizes live resources before recording and settles them against the batches actually submitted.

The module exists so application/editor frame drivers never own transient pool state and never talk
directly to GPU Runtime transient ledger records. Application can pass frame-resource context and
GPU retirement tokens through neutral hooks, but the concrete render pipeline remains the pool and
ledger owner. The Application-side `RenderFrameTransaction` owns only orchestration and resource
disposition: it rejects a graph that requires transient resources when the selected profile cannot physicalize them. It aborts unsubmitted work, and retires resources touched by a submitted prefix against that prefix’s frontier.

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
Graph::Compile(topology) → compilePlan
  → if RequiresTransientPhysicalization(): check the selected runtime profile
  → BuildPhysicalizationPlan(compilePlan, device, budgetInput)
  → Physicalize(compilePlan, plan, pool, device, sink, slot, rollbackToken, policy[, diagnostics])
  → record with Graph::Execute (single list) or Graph::ExecuteBatch (per actual queue)
  → abort unsubmitted work | settle submitted batches with their GPU frontier
  → frame-slot retirement notification covers Graphics
  → CollectRetiredSlot checks remaining Copy/Compute points before reuse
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
state. The cached FrameGraph layout supplies each block's member indices and reuse signature.
Physicalization reduces the current frame's barriers once into a final-state table indexed by
resource handle. The pool stages these states and commits them only after successful
submission, so an unsubmitted abort never advances the reusable-state contract. The graph itself
stores no hidden mutable cross-frame state.
The strict default still requires explicit slot release; active/submitted entries are never replaced.

For a subscribed pool, `OnFrameSlotRetired` confirms only the Graphics part of a `SubmittedPending` entry. If that was its only queue, the entry becomes `CachedRetired` immediately; otherwise `CollectRetiredSlot` checks the remaining queue points. Without a lifecycle subscription, the device must report the whole submitted frontier retired. A notification for a never-submitted active entry poisons it instead of making it reusable.

## 设计决策

| 决策 | 理由 |
|---|---|
| Keep compile device-free | `FrameGraph::Compile()` still produces deterministic lifetime/barrier/alias metadata without reading device limits or allocating GPU resources. |
| Pool is owned by the concrete pipeline | Pool reuse policy is tied to the pipeline's frame lifecycle and frame-resource count. Application only drives the neutral hook and must not own render-domain transient resources. |
| Backing compatibility is distinct from placed-handle identity | A retired block may fit a different layout if its capacity, alignment, memory/heap compatibility and allowed resource kinds satisfy the new requirements. Retaining an existing placed handle also requires the matching member signature and placement, including creation-time clear metadata. Concurrent members use disjoint byte ranges; handing overlapping bytes to another member requires ordering, first-use initialization and an alias barrier. |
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
