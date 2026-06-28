---
id: gpu-resource-bridge
layer: 2
title: GPU Resource Bridge
status: v0
path: engine/rendering/gpu_bridge/
group: renderer
cmake_targets: [duct_gpu_bridge, duct_gpu_runtime]
depends_on: [core, rendering-rhi]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L2: GPU Resource Bridge

## 职责

`duct_gpu_bridge` owns GPU-side resource upload/lifetime glue above RHI and below Resource/Scene.
It manages GPU objects and upload operations; it does not know asset GUIDs, `.ductbundle` files,
ECS components, materials, or scene entities. `duct_gpu_runtime` is the RF-10 L2 runtime seam for
backend-neutral allocation tracking, descriptor/bindless runtime handles, upload/readback tickets,
retirement, and diagnostics. It only borrows `rhi::RHIDevice`.

本文是 GPU bridge 总入口。Descriptor/bindless、pipeline cache、GPU memory、frame resource sync、
CPU resource upload glue 已拆到专门文档。

## 依赖

- `03a-rendering-rhi.md` - RHI handles, buffers, textures, command list, copy operations.
- `foundation-lifetime.md` - owner/borrowed/shutdown/GPU retirement rules.
- `03e-descriptor-bindless.md` - planned descriptor allocator and bindless slot ownership.
- `03f-pipeline-cache.md` - planned pipeline layout/cache contracts.
- `03g-gpu-memory.md` - planned allocator, budget, and residency boundary.
- `03h-frame-resources-sync.md` - planned frame-local resources and fence/timeline retirement.
- `03d-gpu-upload.md` - adjacent L4 glue target that may depend on Resource.

## 当前 v0

Current `engine/rendering/gpu_bridge/` scope:

| Area | Current contract |
|---|---|
| Targets | `duct_gpu_bridge` and `duct_gpu_runtime`, both depend only on `duct_core` and `duct_rhi`. |
| Owner | Created from an `RHIDevice&`; bridge does not own the device. |
| Buffer upload | `UploadBuffer` supports CPU-visible write and GPU-only staging/copy paths. |
| Texture upload | `UploadTexture2D` supports explicit-format, tightly packed staging uploads for RGBA8/RGBA16F/R16G16F texture subresources; padded `rowPitch` is rejected until `bufferRowLength` plumbing is owned end to end. |
| Runtime seam | `GpuRuntime::Create()` accepts an explicit borrowed `RHIDevice*` and rejects null devices; no Resource, Scene, ECS, Application, Editor, backend-private, descriptor allocator backend, or upload queue execution dependency is permitted in L2 runtime. |
| Runtime handles | `duct_gpu_runtime` defines generation-safe runtime-only handles for allocation tracking, descriptor allocation, bindless slots, upload tickets, and readback tickets. They are not persistent identity and are not serialized. |
| Runtime allocation ledger | `GpuAllocationDesc` / `GpuAllocationHandle` / ledger snapshots describe runtime-controlled pools, staging/readback/tickets, descriptors, bindless slots, and placed/transient suballocation intent. They do not mirror every committed RHI buffer/texture. |
| Descriptor/bindless v0 | The runtime owns fixed-capacity global/frame/transient descriptor pools, fixed-capacity bindless slot tables, sampler cache lifetime, index+generation+kind handles, stale-handle rejection, retirement by `rhi::GpuProgressValue`, write-token validation, and scope/table/type/capacity/high-water exhaustion diagnostics. Backend descriptor heap/set integration remains later RF-10/product-path work. |
| Upload/readback v0 | Upload/readback tickets expose explicit `Staged -> Submitted -> WaitingForGpu -> Resident/Ready` retirement by `rhi::GpuRetirementToken`. Worker entry points may stage/enqueue, while Submitted advancement remains render-owner-only. |
| Concurrency | Public allocation, descriptor/bindless, upload, and readback entry points are thread-safe through a v0 coarse mutex. Same-slot descriptor writes require a runtime-issued write token; concurrent same-slot writes are rejected instead of racing silently. |
| Error policy | Invalid device/resource/data/copy failures return `Result<T>`/`Result<void>` errors. |
| Layer boundary | No dependency on Resource, Scene, ECS, importer, JSON, or Vulkan-native app code. |

Adjacent but separate:

- `duct_gpu_upload` depends on Resource + GPU Bridge + RHI and uploads `MeshResource` into
  `GpuMeshBuffers`.
- `duct_gpu_upload` is not part of `duct_gpu_bridge`; it is L4 glue where Resource and GPU meet.

## Split Documents

| Doc | Owns |
|---|---|
| `03d-gpu-upload.md` | CPU resource to GPU buffer/texture/material upload glue. |
| `03e-descriptor-bindless.md` | Descriptor pool ownership, global/frame/transient pools, bindless slots. |
| `03f-pipeline-cache.md` | Pipeline cache key/versioning, reflection compatibility, driver/device compatibility. |
| `03g-gpu-memory.md` | GPU allocator/VMA boundary, budget tracking, residency and eviction signal policy. |
| `03h-frame-resources-sync.md` | Per-frame command pools, upload chunks, descriptor reset, fence/timeline values. |

## Boundary Rules

1. Public bridge APIs use RHI-native handles and descriptors only.
2. Vulkan `Vk*` objects remain backend-private behind RHI.
3. Bridge handles and bindless slots are runtime-only; they are never serialized asset identity.
4. Bridge can signal upper layers about memory pressure or failed uploads, but cannot choose which asset to evict.
5. Bridge must not silently fallback to default textures, buffers, or descriptors.
6. GPU destruction must obey fence/timeline retirement or explicit shutdown `WaitIdle()` paths.
7. Fixed pool growth is not a long-term scaling policy; descriptor and memory growth must be budgeted and observable.

## Planned Work

- Async upload queue with staging ring, retirement tracking, and explicit `WaitingForGpuUpload` state.
- Descriptor allocator and bindless table owned by bridge or a bridge-adjacent GPU runtime owner.
- Pipeline cache integration after shader reflection owns layout/push-constant contracts.
- GPU allocator/budget reporting before aliasing, residency, or eviction APIs.
- Frame resource sync API that separates per-frame transient resources from long-lived GPU resources.

## 设计决策

| 决策 | 理由 |
|---|---|
| Keep bridge below Resource/Scene | GPU lifetime infrastructure must remain reusable for immediate RHI users and scene rendering. |
| Keep `duct_gpu_upload` separate | Resource-to-GPU conversion needs Resource dependency; the bridge itself must not. |
| Split descriptor/memory/sync docs | Each has distinct ownership and hazard rules; one monolithic bridge doc hid the hard parts. |
| Use explicit `Result<T>`/`Result<void>` failures | Upload and lifetime errors must be visible to renderer/resource code. |

## 被依赖

- `03d-gpu-upload.md` - uses bridge upload primitives for CPU resources.
- `03c-rendering-scene.md` - consumes GPU resources prepared by bridge/upload systems.
- `06d-runtime-resource-resolution.md` - future residency/load states coordinate with GPU upload completion.
- `11-editor.md` and `30-debugging.md` - future GPU debugging views consume bridge statistics.
