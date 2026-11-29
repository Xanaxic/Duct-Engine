---
id: gpu-runtime
layer: 2
title: GPU Runtime
status: v0
path: engine/rendering/gpu_runtime/
group: renderer
cmake_targets: [duct_gpu_runtime]
depends_on: [core, rendering-rhi]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L2: GPU Runtime

## 职责

`duct_gpu_runtime` is the single GPU lifecycle, descriptor, upload/readback ticket, retirement, and
diagnostic owner above RHI. It borrows `rhi::Device`; it does not own backend-native allocation
objects, asset GUIDs, `.ductbundle` files, ECS components, materials, or scene entities.

RF-10 product flow is:

```text
Application / EngineContext
  -> render-runtime / forward pipeline
  -> render_residency::Manager
  -> gpu_runtime::Runtime
  -> RHI backend
```

`duct_render_residency` owns typed mesh/texture/material/environment residency records and consumes
runtime upload tickets. Forward/postprocess tonemap also routes bind group and sampler ownership
through the runtime. `duct_gpu_upload` remains a Resource-facing request builder; execution, ticket
state, visibility proof, descriptor ownership, and retirement are runtime responsibilities.
Forward startup residency opens one move-only `UploadTransaction`, threads it through
scene extraction plus mesh/texture/material/environment resolution, and submits it at the explicit
pre-frame boundary. Records remain `Uploading` until the synchronous batch proof succeeds.

For integration fault tests, `CreateDesc::uploadStagingAllocationProbe` may reject a staging
allocation on the upload owner thread. The resulting error uses the same ticket cleanup and
propagation as an RHI allocation failure. It is empty in the product runtime; there is no editor
command, configuration setting, retry, or alternate upload path associated with it.

本文是 GPU Runtime 总入口。Descriptor/bindless、pipeline cache、GPU memory、frame resource sync、
CPU resource upload glue 的细节仍拆到专门文档。

## 依赖

- `03a-rendering-rhi.md` - RHI handles, buffers, textures, command list, copy operations.
- `foundation-lifetime.md` - owner/borrowed/shutdown/GPU retirement rules.
- `03e-descriptor-bindless.md` - planned descriptor allocator and bindless slot ownership.
- `03f-pipeline-cache.md` - planned pipeline layout/cache contracts.
- `03g-gpu-memory.md` - planned allocator, budget, and residency boundary.
- `03h-frame-resources-sync.md` - planned frame-local resources and fence/timeline retirement.
- `03d-gpu-upload.md` - adjacent L4 glue target that may depend on Resource.

## 当前 v0

Current `engine/rendering/gpu_runtime/` scope:

| Area | Current contract |
|---|---|
| Target | `duct_gpu_runtime` depends only on `duct_core` and `duct_rhi`. The legacy bridge target and public include path are deleted. |
| Owner | Constructed only through `gpu_runtime::Runtime::Create()`. Application owns one runtime when rendering is enabled; `EngineContext`, forward pipeline, and render residency borrow it. |
| RHI resources | Runtime-owned buffer, texture, and bind group creation/destruction go through `Create*` / `Retire*` APIs. Actual backend allocation remains owned by RHI. Compute storage-image groups use `DescriptorKind::StorageTexture`; a write selects one mip of an existing texture, not a separately leased view. Keep the texture and descriptor version alive through their last submission. |
| Retirement | Runtime records use explicit `rhi::GpuRetirementToken`. Allocation records transition `Live -> Retiring -> Free`; sampler records transition `Live -> Retiring` and cannot be resurrected while pending retire. `CollectRetired()` is the only reuse/destroy gate. One-off buffer, texture, bind group, and sampler cleanup after idle or synchronous completed work uses `gpu_runtime::RetireAfterCompletedWork()`. Bulk asynchronous owners such as the reflection encoder retain one real completion proof for their owned group, call the existing `Retire*` / `ReleaseSampler` APIs with that proof, and let normal runtime collection reclaim the group; they do not create another general cleanup helper. |
| Runtime handles | Generation-safe runtime-only handles cover allocation tracking, descriptor allocation, bindless slots, upload tickets, and readback tickets. They are not persistent identity and are not serialized. |
| Upload execution | Synchronous buffer, texture and batch uploads share one bounded CPU-to-GPU staging buffer per submission. The configured capacity (64 MiB by default) limits that buffer, not a request or batch total. Each chunk packs aligned buffer spans and texture block rows or complete Z slices, then uses one RHI blocking-copy submission and wait before reusing the same staging offsets. A small batch still takes one submission. The batch owns one CPU snapshot of each queued source; immediate uploads borrow their caller's span. Copy success publishes all tickets together; a later chunk failure leaves earlier GPU bytes written but no tickets resident. Residency transactions discard their pending resources on failure. Empty submits and direct CPU-visible writes do not issue copies. |
| Texture layout | Runtime upload validation derives storage blocks from the actual format and supports, mip/layer/subresource bounds, tight or padded source `rowPitch`, and backend-aligned RHI copy layout via `bufferRowLength`/`bufferImageHeight`. When the source pitch differs from the GPU pitch (for example D3D12 256B rows), upload writes each source row to its aligned position in the reusable buffer. A texture is too large only when one aligned block row cannot fit. BC1/3/5/7/BC6H uploads use `ceil(width/4) * blockBytes` per row and `ceil(height/4)` rows, including one-block tail mips; staging padding and runtime texture estimates use the same layout. Optional explicit block metadata is a consistency assertion, not an override. Depth/stencil uploads remain unsupported. |
| Descriptor/bindless v0 | The runtime owns fixed-capacity global/frame/transient/bindless-table/sampler-cache descriptor scopes, bind group allocation/update/retirement, bindless slot records, sampler cache lifetime, stale-handle rejection, bind-group write tokens, and scope/table/type/capacity/high-water diagnostics. Production forward residency and postprocess tonemap descriptor/sampler paths use these runtime APIs instead of direct RHI allocation/free. |
| Runtime allocation ledger | `gpu_runtime::AllocationDesc` / `gpu_runtime::AllocationHandle` / ledger snapshots describe runtime-controlled pools, staging/readback/tickets, descriptors, bindless slots, staging ring occupancy, readback queue occupancy, and placed/transient suballocation intent. They do not mirror every committed RHI buffer/texture. |
| Runtime setup diagnostics | `gpu_runtime::Runtime::CaptureSetupDiagnostics()` reports setup-visible support/unsupported state for buffer-device-address/GPU virtual address, acceleration structures, sparse/tiled binding, texture compression, and defrag relocation. `DeviceAddressable` usage is rejected unless the borrowed RHI device advertises the named capability. Sparse/tiled binding is modeled as its own future allocation strategy, not as a placed-resource variant. |
| Runtime pressure/leak diagnostics | Application wires the OS budget provider; `RefreshMemoryBudgetIfDue` samples at the owner-thread boundary and publishes the snapshot and `LocalVramBudget` together. Readers share the 1 Hz result. Fresh transient backing debits the same budget revision across frame slots. The debit lasts through reuse and queued release; a safe release of that backing restores room only in its original revision. Asset eviction selection stays with residency; the runtime queues an entry’s indexed row, unshared slots and native resources together against one submitted Graphics frontier. The deterministic ledger and split leak reports remain independent of OS availability. |
| Readback completion | `FinishReadback(ticket, bytes)` promotes only retired submissions to Ready, reads or discards, and clears the caller's ticket after consumption even when the native read fails. An empty output discards. Pre-consumption failures retain the ticket. The buffer overload also retires and clears one-shot storage with its actual submission token before propagating the read error; cleanup failure is attached as a related error. Reusable statistics buffers use the ticket-only overload. The lower-level `ReadReadback(ticket, bytes)` retains its existing by-value API and consumes after a native read attempt, including failure. |
| Readback export budget | `ReadbackQueueCapacityBytes()` exposes the immutable configured capacity. Complete lighting tiers stream bounded chunks through the existing ticket states; callers do not enlarge the shared queue or read incomplete results. |
| Upload submission diagnostics | `CaptureUploadSubmissionDiagnostics()` separates direct-write operations/bytes from staging-copy operations/bytes and reports blocking submission count, cumulative blocking nanoseconds, and maximum copies per submission. Counters cover completed chunks, including those completed before a later failure; byte counts include texture copy pitch padding, not alignment gaps between regions. The allocation probe observes the staging buffer once per synchronous upload or batch. |
| Concurrency | Runtime-owned global allocation, descriptor/bindless, ticket, and readback state is protected by a v0 coarse mutex. Each move-only `gpu_runtime::UploadBatch` is caller-confined while open; concurrent mutation of the same batch is not supported. Same-slot descriptor writes and same-handle bind group updates require runtime-issued write tokens; concurrent same-slot writes or update-vs-retire races are rejected instead of racing silently. |
| Error policy | Invalid device/resource/data/copy failures return `Result<T>`/`Result<void>` errors. |
| Layer boundary | No dependency on Resource, Scene, ECS, importer, JSON, or Vulkan-native app code. |

Adjacent but separate:

- `duct_gpu_upload` depends on Resource + GPU Runtime + RHI and builds typed upload requests for
  `MeshResource`.
- `duct_gpu_upload` is not a lifecycle owner; actual execution and ticket retirement stay in
  `duct_gpu_runtime`.

## Split Documents

| Doc | Owns |
|---|---|
| `03d-gpu-upload.md` | CPU resource to GPU buffer/texture/material upload glue. |
| `03e-descriptor-bindless.md` | Descriptor pool ownership, global/frame/transient pools, bindless slots. |
| `03f-pipeline-cache.md` | Pipeline cache key/versioning, reflection compatibility, driver/device compatibility. |
| `03g-gpu-memory.md` | GPU allocator/VMA boundary, budget tracking, residency and eviction signal policy. |
| `03h-frame-resources-sync.md` | Per-frame command pools, upload chunks, descriptor reset, fence/timeline values. |

## Boundary Rules

1. Public runtime APIs use RHI-native handles and descriptors only.
2. Vulkan `Vk*` objects remain backend-private behind RHI.
3. Runtime handles and bindless slots are runtime-only; they are never serialized asset identity.
4. Runtime can signal upper layers about memory pressure or failed uploads, but cannot choose which asset to evict.
5. Runtime must not silently fallback to default textures, buffers, or descriptors.
6. GPU destruction must obey fence/timeline retirement or explicit shutdown `WaitIdle()` paths.
7. Fixed pool growth is not a long-term scaling policy; descriptor and memory growth must be budgeted and observable.
8. Future unsupported backend tiers must be observable during setup; acceleration-structure,
   sparse/tiled, compression, DeviceAddressable, and defrag seams cannot silently fall back to
   ordinary buffers, placed resources, or default descriptors.
9. `render_residency::Manager` allows one active upload transaction. Every residency request during
   that window must join it; success publishes all new records as `Resident`, while submit failure,
   explicit abort, or RAII destruction rolls every new record back in reverse dependency order.

## Planned Work

- Async/multi-queue backend execution of the upload/readback queue against dedicated copy command
  lists; the current explicit batch is deliberately single-queue, synchronous, and completion-proven.
- Persistent asynchronous physical staging rings remain deferred. The explicit StageUpload ticket/ring contract is separate from the bounded blocking-copy path.
- Shader-visible bindless table binding and material indirection beyond the current typed residency path.
- Pipeline cache integration after shader reflection owns layout/push-constant contracts.
- Backend execution still needs to wire pressure/leak diagnostics into product debug views and streaming
  policy owners; L2 already reports signals but does not choose assets to evict.
- Live ray-tracing execution, virtual texture streaming policy, sparse/tiled page binding, and
  defrag relocation execution remain outside GPU Runtime; the runtime only exposes named capability,
  allocation strategy, ledger, and diagnostic contracts.
- Frame resource sync API that separates per-frame transient resources from long-lived GPU resources.

## 设计决策

| 决策 | 理由 |
|---|---|
| Keep runtime below Resource/Scene | GPU lifetime infrastructure must remain reusable for immediate RHI users and scene rendering. |
| Keep `duct_gpu_upload` separate | Resource-to-GPU conversion needs Resource dependency; the runtime itself must not. |
| Split descriptor/memory/sync docs | Each has distinct ownership and hazard rules; one monolithic bridge doc hid the hard parts. |
| Use explicit `Result<T>`/`Result<void>` failures | Upload and lifetime errors must be visible to renderer/resource code. |

## 被依赖

- `03d-gpu-upload.md` - builds Resource-facing upload requests for runtime execution.
- `03c-rendering-scene.md` - consumes GPU resources prepared by runtime/upload/residency systems.
- `06d-runtime-resource-resolution.md` - future residency/load states coordinate with GPU upload completion.
- `11-editor.md` and `30-debugging.md` - future GPU debugging views consume runtime statistics.
