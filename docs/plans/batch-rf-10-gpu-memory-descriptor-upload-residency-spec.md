# Batch RF-10 — GPU Resource Runtime / Memory / Descriptor / Upload / Residency Spec

> Status: implementation closeout — 2026-06-29
> Depends on: RF-09
> Blocks: RF-11, RF-14, RF-15, RF-16
> Scope: RHI-backed GPU resource runtime, mature backend allocators, monotonic GPU progress,
> descriptor ownership, upload/readback, retirement, typed render residency,
> old scene-renderer GPU cache removal
> Language: Chinese

## Closeout — 2026-06-29

RF-10 最终采用“新建 `duct_gpu_runtime`，迁移有效能力后删除旧 bridge target/public include path”的机械路线。
生产路径收口为：

```text
Application / EngineContext
  -> render-runtime / forward pipeline
  -> RenderResidencyManager
  -> GpuRuntime
  -> RHI backend
```

Closeout 判断：

- `GpuRuntime` 是唯一 GPU lifecycle / descriptor / upload / readback ticket / retirement owner。
- `duct_gpu_upload` 只保留 Resource-facing upload request builder 职责，不执行真实生命周期。
- `RenderResidencyManager` 是 mesh/texture/material/environment typed residency owner，并消费 runtime upload tickets。
- Forward tonemap/postprocess bind group 与 sampler lifetime 也经由 `GpuRuntime`；postprocess pass
  不再直接从 RHI allocate/free descriptors 或 sampler。
- 旧 bridge target、旧 public include path 和旧 bridge 单元测试不保留兼容窗口。
- Vulkan copy 当前仍是单队列同步 submit+wait，但必须产生可验证 monotonic completed `GpuRetirementToken`。
- D3D12 RF-10 范围保持 contract parity + explicit unsupported diagnostics；resource/copy/draw execution 由 RF-11 接。

仍属后续批次而非 RF-10 未完成项：

- dedicated async transfer queue / multi-queue ownership transfer execution。
- shader-visible bindless product draw path。
- depth/stencil、block-compressed texture upload。
- virtual texture streaming、live sparse/tiled page binding、ray tracing execution、live defrag relocation。

## 0. 执行立场

RF-10 是 Duct Engine 成熟渲染地基的一次硬收口，不是给当前代码续命的兼容补丁。

本批次按“最终成熟工业级引擎标准”写计划和执行。只要方向正确，重构、重写、删除旧代码、
调整 CMake target、补前置模块、补架构文档都属于 RF-10 的正常工作；不得因为当前代码方便、
短期测试容易或旧接口还在用，就保留会污染长期架构的折中层。

硬约束：

- 不做临时兼容层、不保留双轨 public contract、不把迁移源包装成最终能力。
- 不让 `scene_renderer` 继续拥有 GPU residency/cache/descriptor/fence retirement。
- 不把 raw Vulkan allocation 或手写 D3D12 heap/suballocation manager 当作 production 完成态。
- 不用 runtime handle、RHI handle、descriptor slot、bindless slot 冒充持久资产身份。
- 发现 RF-10 缺少成熟引擎必需元素时，先补计划，再按最终成品标准实现。

## 1. 目标

建立最终可长期承重的 GPU resource runtime foundation：

- backend-neutral GPU allocation / descriptor / upload / readback / retirement contract。
- RHI 是唯一 native allocator owner；GPU Runtime 基于 RHI backing 拥有 policy / pools /
  tracking / sub-allocation / diagnostics。
- RHI 暴露 committed resource creation 与 backend-neutral backing block / placed-resource seam。
- Vulkan production allocation 通过 VMA-backed backend-private wrapper。
- D3D12 production allocation 通过 D3D12MA-backed backend-private wrapper。
- monotonic GPU progress value 成为 upload/descriptor/allocation retirement 的统一 key。
- descriptor ownership 分层：global、frame、transient、bindless table、sampler cache。
- bindless / descriptor-indexing 是 product scene / GPU-driven / meshlet path 的强制 baseline，
  缺少能力时 setup 失败，不生成 parallel bound fallback renderer。
- public allocation / descriptor / upload entry points 从一开始就是 thread-safe contract；
  submit / present / swapchain lifecycle 仍由 render owner 串行拥有。
- staging ring、upload ticket、readback ticket、fence/timeline retirement 和 failure visibility。
- typed render residency owner，接管 mesh / texture / material / environment GPU runtime state。
- `scene_renderer` 退回 scene extraction owner，只输出 `RenderItemBatch` / `VisibilitySet` /
  scene data，不再持有 GPU residency container。
- renderer-facing diagnostics 覆盖 budget、pressure、descriptor exhaustion、upload failure、
  stale handle、retirement hazard、device-lost invalidation。
- docs / ArchMap / README / CODEBASE_REALITY 与实现后的真实边界同步。

最终状态必须让 RF-11 D3D12 resource/draw parity、RF-14 lighting/shadows/sky、RF-15 GPU-driven
rendering 和 RF-16 meshlet/virtual geometry 直接消费同一套 GPU runtime/residency contract，
而不是重新设计 resource lifetime。

## 2. 非目标

- 不实现完整 streaming world、asset hot reload UI、asset browser 或 editor import UI。
- 不实现 RF-11 的 D3D12 full draw parity；RF-10 只把 D3D12MA allocator、descriptor/runtime
  lifecycle 和资源创建前置 contract 闭合。
- 不实现 RF-15 GPU-driven renderer、indirect draw/culling pipeline 或 visibility buffer。
- 不实现 RF-16 mesh shader / virtual geometry renderer。
- 不实现完整 sparse virtual texture page streaming，但必须定义 texture streaming / tiled
  resource / virtual texture residency seam 和 unsupported diagnostics。
- 不实现完整 ray tracing renderer，但必须定义 acceleration structure memory / scratch /
  BLAS/TLAS residency seam 和 unsupported diagnostics。
- 不实现完整 GPU device-address / ray-tracing execution path，但必须定义 buffer-device-address /
  GPU virtual-address capability、allocation usage flag 和 setup-time unsupported diagnostics。
- 不让 Resource layer 单独决定 GPU eviction；Resource 可以请求、观察、响应 pressure signal，
  但 GPU runtime 不理解持久资产业务策略。
- 不拥有 PSO / pipeline cache / shader module 的 GPU 内存与生命周期；这些属于 shader_system，
  RF-10 不为其分配 budget class，也不把它们纳入 residency/retirement owner。RF-10 只保证
  descriptor/root-signature binding contract 对其可用。

## 3. 当前 repo 事实

### 3.1 已有目标与文件

| 当前事实 | 证据 |
|---|---|
| `duct_gpu_bridge` 只有 v0 upload glue | `engine/rendering/gpu_bridge/gpu_resource_bridge.h/.cpp` |
| `duct_gpu_upload` 是 Resource -> GPU v0 mesh upload glue | `engine/rendering/gpu_upload/mesh_upload.h/.cpp` |
| Vulkan backend 有 `VulkanGpuAllocator`，但内部仍调用 raw `vkAllocateMemory` / `vkFreeMemory` | `engine/rendering/vulkan/vk_gpu_allocator.*` |
| `vcpkg.json` 已声明 `vulkan-memory-allocator`，但 `duct_rhi_vulkan` 当前未 `find_package(VulkanMemoryAllocator)` | `vcpkg.json`, `engine/rendering/vulkan/CMakeLists.txt` |
| 本地 vcpkg ports 存在 `d3d12-memory-allocator`，package name 为 `D3D12MemoryAllocator` | `extern/vcpkg/ports/d3d12-memory-allocator/portfile.cmake` |
| D3D12 backend 有 descriptor/fence/root-signature proof，但没有 production D3D12MA allocator | `engine/rendering/d3d12/**` |
| Public RHI resource API 已以 `CreateBuffer(BufferDesc{memoryUsage}) -> BufferHandle` / `CreateTexture(TextureDesc) -> TextureHandle` 为资源权威入口 | `engine/rendering/rhi/rhi_device.h`, `engine/rendering/rhi/rhi_resource_desc.h` |
| 当前 frame lifecycle 仍主要是 fence/per-frame-slot v0；timeline retirement 仍是计划目标 | `docs/architecture/01-core/03h-frame-resources-sync.md` |
| `scene_renderer` 仍编译 GPU cache sources | `engine/rendering/scene_renderer/CMakeLists.txt` |
| `GpuMeshCache` / `GpuTextureCache` / `GpuMaterialCache` / `GpuEnvironmentCache` 持有 RHI handles、bind groups、resident bytes、idle-only destroy | `engine/rendering/scene_renderer/gpu_*_cache.*` |
| `03e-descriptor-bindless.md` / `03g-gpu-memory.md` / `03h-frame-resources-sync.md` 仍是 planned 架构文档 | `docs/architecture/01-core/03e-*`, `03g-*`, `03h-*` |
| RF-09 已把 FrameGraph compile owner 定义为 lifetime/state/barrier/alias plan，但真实 allocator/residency/physical reuse 归 RF-10 | `docs/plans/batch-rf-09-framegraph-industrialization-spec.md` |
| RF-11 明确依赖 RF-10 的 D3D12MA-backed allocator boundary | `docs/plans/batch-rf-11-d3d12-resource-draw-parity-spec.md` |

### 3.2 当前测试现实

| 当前测试/target | 现实含义 |
|---|---|
| `duct_test_gpu_upload` | 当前是 custom target，依赖 `duct_test_gpu_mesh_upload`，不等于完整 upload runtime test。 |
| `duct_test_vulkan_gpu_allocator` | 覆盖现有 raw-allocation wrapper 行为；RF-10 后必须改为 VMA-backed production wrapper test。 |
| `duct_test_vulkan_descriptor_pool_manager` | 覆盖当前 growable explicit-set pool；不能当作最终 descriptor model test。 |
| `duct_test_d3d12_descriptor_pipeline` | 覆盖 D1 bounded descriptor storage/root-signature proof；不是完整 global/frame/transient allocator。 |
| `duct_test_gpu_mesh_cache` / texture/material/environment cache tests | 当前锁定 scene_renderer cache 行为；RF-10 需要迁移/重写为 render residency tests，旧 tests 不保留双轨。 |

## 4. 最终架构决策

### 4.1 Model A+：RHI 是唯一 native allocator，GPU Runtime 拥有 policy/pools/tracking

RF-10 采用 Model A+。成熟跨平台 RHI 的分配权威必须在 RHI device/backend 内部，VMA/D3D12MA
永远只属于 backend-private implementation。GPU Runtime 不直接调用 VMA/D3D12MA，不调用
`vkAllocateMemory` / `ID3D12Device::*Heap*`，也不创建第二套 resource identity。

最终 owner 划分：

| Owner | Layer | Target | Native allocator? | 职责 |
|---|---:|---|---|---|
| RHI backend | L2 | `duct_rhi_vulkan`, `duct_rhi_d3d12` | Yes, backend-private only | Device/resource authority, committed buffer/texture creation, backend-neutral backing block primitive, placed buffer/texture primitive, native allocator integration, authoritative live-allocation ledger, memory budget/heap stats, backend resource destroy. |
| GPU Runtime | L2 | `duct_gpu_runtime` | No | Backend-neutral memory vocabulary, budget class, pressure level, descriptor/bindless allocator, staging/readback rings, runtime-controlled sub-allocation policy over RHI backing blocks, upload/readback ticket lifecycle, retirement queues, diagnostics/tracking records for its own pools. |
| Render Residency | L5 | `duct_render_residency` | No | Typed mesh/texture/material/environment runtime residency records and caches. 消费 persistent Resource/RenderAssets schema，但只保存 runtime GPU state。 |

RHI must expose two resource creation classes:

1. **Committed resource creation**：现有 `CreateBuffer` / `CreateTexture` 语义继续作为普通
   buffer/texture 的权威路径。RHI handle 是资源本体。small committed resources 依赖 RHI
   backend allocator 的 internal suballocation（VMA/D3D12MA），GPU Runtime 不为它们再建
   mirror ledger。
2. **Backing block + placed resource seam**：RHI 提供 backend-neutral backing block allocation
   和 placed buffer/texture creation primitive。内部仍通过 VMA/D3D12MA；public contract 不暴露
   backend allocation object。GPU Runtime 和 FrameGraph 只能在这个 seam 上做 transient backing、
   sub-allocation、conservative reuse 和后续 aliasing。

Ledger / budget authority is split, not duplicated:

- RHI backend owns the authoritative live-allocation ledger and budget data. Its source of truth is
  the backend allocator/device state, including VMA/D3D12MA stats and backend-created committed
  resources/backing blocks.
- GPU Runtime owns only the ledger for resources it controls: descriptor/bindless slots, staging
  chunks, readback chunks, upload/readback tickets, retirement queues, and placed/transient
  suballocations over RHI backing blocks.
- GPU Runtime obtains memory budgets through RHI snapshots. It must not mirror every RHI committed
  buffer/texture as a second allocation table.
- Shutdown leak diagnostics are two-channel: RHI reports committed/backing resource leaks; GPU
  Runtime reports pool/descriptor/ticket/transient-suballocation leaks.

`GpuAllocationHandle` 是 runtime-only tracking record，用于 budget、diagnostics、retirement 和
debug ownership；它不是与 `BufferHandle` / `TextureHandle` 竞争的第二套资源身份。

Intra-L2 dependency direction is a hard DAG: `duct_gpu_runtime` may depend on `duct_rhi`; `duct_rhi`,
`duct_rhi_vulkan`, `duct_rhi_d3d12` and `duct_rhi_dispatch` must never depend on or include
`duct_gpu_runtime`. RF-10 must update `tools/check_include_boundaries.py` if the new target names are
not covered by existing `gpu_bridge` rules.

`duct_gpu_bridge` 是迁移源，不是最终 target。执行 RF-10 时必须选择：

1. 直接将 `duct_gpu_bridge` 演进/重命名为 `duct_gpu_runtime` 并更新所有引用；或
2. 新建 `duct_gpu_runtime`，迁移全部有效代码后删除 `duct_gpu_bridge` target。

无论采用哪种机械路径，RF-10 acceptance 时不得同时保留 `duct_gpu_bridge` 和
`duct_gpu_runtime` 作为两套 public GPU lifecycle owner。若为了分步提交短暂并存，必须在同一
RF-10 批次内删除旧 target 和旧 public include path。

### 4.2 Real entry path

最终产品路径必须是：

```text
Application / Editor product frame owner
  -> RenderSetup / RenderFrameLifecycle
  -> RenderRuntimeInstance
  -> ForwardRenderPipelineInstance
  -> SceneRenderer::OnUpdate()
  -> RenderItemBatch / VisibilitySet
  -> RenderResidencyManager
  -> GPU Runtime
       -> policy / pools / descriptors / upload / retirement / diagnostics
  -> RHI backend
       -> committed resources / backing blocks / placed resources
       -> Vulkan VMA-backed production allocations internally
       -> D3D12 D3D12MA-backed production allocations internally
  -> FrameGraph execution / submit / present
  -> retirement advancement
```

Scene extraction path：

```text
Scene / ECS / Resource read-only data
  -> SceneRenderer
  -> RenderItemBatch + diagnostics
```

GPU residency path：

```text
RenderItemBatch + resolved Resource/RenderAssets policy
  -> RenderResidencyManager
  -> MeshResidency / TextureResidency / MaterialResidency / EnvironmentResidency
  -> GPU Runtime handles + descriptor/bindless state
```

### 4.3 Hard invariants

- GPU Runtime 不依赖 Resource、Scene、ECS、Application、Editor、Forward pipeline。
- Render Residency 可以依赖 Resource/RenderAssets，但不写持久格式，不保存 backend-private handles。
- `scene_renderer` 不包含 GPU cache source files，不拥有 `residentBytes`、descriptor lifetime、
  bind group lifetime、upload queue、fence retirement、eviction policy。
- `render_assets` 仍是 CPU/cook-facing schema policy，不保存 runtime residency state。
- Backend allocators hidden behind backend-private wrappers；public RHI/GPU runtime contract 不出现
  VMA/D3D12MA/VkDeviceMemory/ID3D12Heap/private allocation object。
- RHI 是唯一 native allocator owner，并持有 authoritative allocation ledger / budget stats；GPU
  Runtime 只能为自己的 pools、descriptors、tickets、staging/readback chunks 和 placed/transient
  suballocations 做 tracking 和 diagnostics。
- Committed buffer/texture 的 internal suballocation 属于 RHI backend allocator；GPU Runtime
  只在 RHI backing block / placed-resource seam 上做 runtime-controlled suballocation。
- `GpuAllocationHandle` 是 tracking row，不是 resource identity；RHI `BufferHandle` /
  `TextureHandle` 仍是 GPU resource 本体。
- Descriptor slot / bindless slot 是 runtime-only handle，包含 index + generation + type/kind。
- Product scene rendering / GPU-driven / meshlet path requires bindless-capable backend setup。
  缺少 baseline feature 时 setup 失败并输出 diagnostics；不得生成 parallel bound fallback renderer。
- 保留一个命名且狭窄的 conventionally-bound set：global/per-frame UBO、sampler heap、
  editor/ImGui overlay。它不是 bindless fallback，也不能泛化到 material/scene render path。
- Public allocation / descriptor / bindless / upload request staging/enqueue entry points are
  thread-safe from day one. v0 可以 coarse lock；future 可以优化为 per-thread sub-allocator /
  lock-free queue without public contract change。
- Upload `Staged -> Submitted` transition is render-owner frame-flush work. Worker threads may stage
  bytes and enqueue tickets; they must not GPU-submit copy command buffers.
- Submit / present / swapchain ownership remains render-owner serialized; it is not a thread-safe
  public operation。
- Shader 只接收 slot index 或 bind group layout contract；CPU update/free/validate 必须检查 generation。
- Resource layer 可以监听 memory pressure / residency events，但不在 L2 决定驱逐哪个资产。
- Device-lost invalidates runtime residency through explicit state, not silent reset.

## 5. Public contract to define

所有名字可以在实现中按 repo style 调整，但语义必须完整存在。

### 5.1 GPU Runtime allocation and RHI budget visibility

`GpuAllocation*` names describe GPU Runtime tracking/sub-allocation, not native allocation
ownership. RHI committed resources and RHI backing blocks are accounted by the RHI authoritative
ledger. GPU Runtime diagnostics can reference RHI handles/backing handles, but must not create a
second full copy of the RHI allocation ledger.

| Contract | Required fields / rules |
|---|---|
| `GpuMemoryDomain` | `DeviceLocal`, `DeviceLocalHostVisible`, `Upload`, `Readback`, `TransientFrame`, `BackendPrivate`, `AccelerationStructure`, `AccelerationStructureScratch`; each domain declares coherency/mapping requirements. `DeviceLocalHostVisible` represents UMA / ReBAR direct-write memory and is not a staging ring alias. |
| `GpuAllocationUsageFlag` | shader read/write, transfer source/destination, staging, readback, `DeviceAddressable`, acceleration-structure input/scratch/output, transient aliasable. |
| `GpuAllocationDesc` | size, alignment, domain, usage flags, resource kind, debug name, creation frame serial, optional budget class; this describes runtime tracking/sub-allocation intent, not native allocation ownership. |
| `GpuAllocationHandle` | index + generation + backend-neutral kind; runtime-only tracking record, never a replacement for RHI `BufferHandle` / `TextureHandle`. |
| `GpuAllocationRecord` | runtime-owned pool/suballocation row only: handle, optional RHI backing block/resource handle, offset, size, alignment, domain, heap/budget class, resource kind, debug name, create/retire serial. It is not used to mirror all committed RHI buffers/textures. |
| `RhiBackingBlockDesc` | domain, size, alignment, allowed placed resource kind, debug name, budget class; owned and created by RHI backend. |
| `RhiBackingBlockHandle` | backend-neutral RHI handle for backing memory block; no VMA/D3D12MA/native heap exposure. |
| `RhiPlacedResourceDesc` | backing block handle, offset, buffer/texture desc, aliasing compatibility key, initial state, initialization/discard policy. If physical aliasing is enabled, first use must be full write, clear or explicit discard and must be paired with the RF-09 aliasing barrier/hazard gate. |
| `GpuMemoryBudgetSnapshot` | read-through view of RHI/native allocator budget and live-allocation stats: per heap/domain budget, usage, allocation count, pressure level, sampled serial. GPU Runtime may append aggregate pool byte usage as a separate section, never object inventory and never as a replacement for RHI stats. |
| `GpuRuntimeLedgerSnapshot` | descriptors, bindless slots, staging/readback chunks, tickets, retirement queues and placed/transient suballocations owned by GPU Runtime. Does not include committed RHI resources except by referenced handle/debug name. |
| `GpuMemoryPressureLevel` | `Normal`, `Warning`, `Critical`, `OutOfBudget` |
| `GpuResourceDiagnostics` | allocation failure, budget pressure, leak/live records split by RHI ledger vs GPU Runtime ledger, late destroy, backend allocator stats, non-preferred heap placement events |
| `GpuMappingCoherency` | persistent mapping allowed, explicit flush required, explicit invalidate required, non-mappable. Upload/readback paths must not infer coherency silently. |
| `GpuDeviceAlignmentRequirements` | RHI-provided device limits used by upload/readback/descriptors: `nonCoherentAtomSize`, `minUniformBufferOffsetAlignment`, `minStorageBufferOffsetAlignment`, buffer-copy offset/row alignment and any backend-required placed-resource alignment. Runtime must query these from RHI, not hardcode constants. |
| `GpuDeviceAddressRequirement` | baseline capability seam for buffers used by AS/RT, future meshlet/GPU-driven paths or explicit device-address shaders. Vulkan requires `VK_KHR_buffer_device_address` / Vulkan 1.3 `bufferDeviceAddress`; D3D12 maps to GPU virtual address support for buffer resources. Missing capability is setup-time unsupported for paths that require it, not a fallback to pointer-like CPU handles. |
| `GpuDefragRelocationRecord` | future seam: old tracking handle, new backing block/offset, generation update, descriptor rebind requirement; RF-10 defines shape but does not need live defrag. |

`GpuMemoryBudgetSnapshot` is bytes/budget accounting. `GpuRuntimeLedgerSnapshot` is object inventory.
Do not put the same per-object pool records in both.

### 5.2 Descriptor and bindless

| Contract | Required fields / rules |
|---|---|
| `DescriptorScope` | `Global`, `Frame`, `Transient`, `BindlessTable`, `SamplerCache` |
| `DescriptorAllocation` | index + generation + scope + type + retire fence/timeline value |
| `DescriptorLifetime` | alive, pending retire, retired, recycled |
| `BindlessSlotHandle` | index + generation + descriptor type; runtime-only and never serialized |
| `BindlessSlotState` | `Free`, `Allocated`, `Resident`, `Retired`, `Recycled` |
| `DescriptorTableDiagnostics` | capacity, high-water mark, exhausted scope/type, stale generation, pending retire count |
| `BindlessFeatureRequirement` | named backend-neutral requirement set used by product scene/GPU-driven paths. |
| `BindlessTableCapacityPolicy` | setup-declared capacity per table/scope from feature tier and project/render budget. Default policy is fixed/preallocated fail-with-diagnostic on exhaustion. Growable tables require an explicit safe-point rebuild/migration contract, generation bump and diagnostics; no silent runtime growth. |
| `BindlessLayoutContract` | shader-visible table role, set/space/binding/register numbering and descriptor type/count contract owned by ShaderSystem reflection / `PipelineLayoutDescriptor`. RF-10 descriptor runtime consumes and validates this named contract; it must not invent implementation-defined Vulkan set ordinals or D3D12 register spaces. |
| `DescriptorWriteConcurrency` | allocation/free and updates to distinct owned slots are public thread-safe entry points; concurrent writes to the same slot/table row require runtime serialization, ownership token validation or caller synchronization. Update-after-bind does not mean CPU-side concurrent descriptor writes are automatically safe. |

Descriptor pools/tables：

- Global pool：long-lived material/environment/system resources。
- Frame pool：dynamic UBO, per-pass/per-frame descriptors, reset only after frame retired。
- Transient pool：command-recording scope / graph execution scope, reclaimed by retirement。
- Bindless table：runtime texture/buffer table with generation-safe slot reuse。
- Sampler cache：deduplicated sampler descriptors with explicit lifetime and destroy order。

Bindless baseline:

- Vulkan product path must query/enable the needed descriptor-indexing features explicitly,
  including `runtimeDescriptorArray`, `descriptorBindingPartiallyBound`,
  `descriptorBindingSampledImageUpdateAfterBind`,
  `descriptorBindingStorageBufferUpdateAfterBind`,
  `descriptorBindingStorageImageUpdateAfterBind`, `descriptorBindingVariableDescriptorCount`,
  `descriptorBindingUpdateUnusedWhilePending`, `shaderSampledImageArrayNonUniformIndexing`,
  `shaderStorageBufferArrayNonUniformIndexing` and `shaderStorageImageArrayNonUniformIndexing`
  where required by the selected pipeline.
- D3D12 product path requires Resource Binding Tier 3 for bindless material/scene tables.
- Missing baseline features fail during setup with diagnostics. This is not a runtime fallback path.
- The conventional bound set is limited to named global/per-frame UBO sets, sampler heaps and
  editor/ImGui overlay. It must not become a second renderer path for materials/textures.

### 5.3 Upload / readback / retirement

| Contract | Required fields / rules |
|---|---|
| `GpuUploadRequest` | target resource handle, subresource, row/slice layout, byte span, source format, debug name |
| `GpuUploadPath` | `StagingCopy` or `DirectWriteDeviceLocalHostVisible`; selected by RHI memory domain/capability and request policy. |
| `GpuUploadTicket` | ticket id, state, path, staged chunk or direct mapped range, optional submitted queue/progress value after render-owner flush, target residency handle, diagnostics |
| `GpuUploadState` | `Staged`, `Submitted`, `WaitingForGpuUpload`, `Resident`, `Failed` |
| `DirectWriteHazardPolicy` | Direct-write is allowed for initial upload or resources/subranges with no in-flight GPU reads/writes. Direct-write update of an already resident resource/subrange requires its last-use progress value to be retired, or it must use `StagingCopy` / per-frame-slot ring instead. |
| `GpuReadbackRequest` | source resource/subresource, requested layout, destination policy |
| `GpuReadbackTicket` | ticket id, state, monotonic progress value, mapped/readable span lifetime |
| `StagingRingDesc` | capacity, alignment, chunk size, queue policy, max in-flight bytes, over-budget policy. Default over-budget policy is fail-with-diagnostic/retry-later, not worker-thread blocking and not silent growth. |
| `GpuRetirementToken` | backend-neutral monotonic GPU progress value + queue class + optional frame serial |
| `GpuRetirementQueue` | pending destroy for buffers, textures, descriptors, staging chunks, AS scratch |
| `GpuQueueOwnershipTransfer` | source queue, destination queue, release/acquire states, required wait/signal value; present even when active RF-10 strategy is single-queue copy. |

Upload rules：

- No upload can publish resident state before the relevant GPU copy/barrier has retired.
- Upload failure must not leave a ready residency record.
- Worker threads may allocate staging chunks, copy CPU bytes and enqueue tickets. They do not perform
  RHI queue submit.
- The render owner performs frame-flush upload scheduling, records copy/barrier commands and moves
  tickets from `Staged` to `Submitted`.
- UMA / ReBAR direct-write path is explicitly represented: `DeviceLocalHostVisible` initial upload,
  or update of a resource/subrange whose last-use progress value has retired, can move
  `Staged -> Resident` after CPU writes and required flush/visibility operations, without
  `Submitted` / `WaitingForGpuUpload`.
- Direct-write update to an already resident resource/subrange that may be referenced by in-flight
  GPU work is forbidden unless gated by retired last-use progress. If that gate is not available,
  use `StagingCopy` or a per-frame-slot/ring-buffered update path.
- Staging ring over-budget returns a visible `Result` diagnostic with retry/backpressure metadata.
  Worker threads must not block waiting for GPU retirement to make space.
- Non-coherent flush/invalidate ranges and dynamic buffer offsets must obey RHI-reported device
  limits such as `nonCoherentAtomSize`, uniform/storage offset alignment and copy offset/row
  alignment. No upload path may hardcode these values.
- Row pitch, slice pitch, mip, array layer, cube face and block-compressed layouts must be explicit.
- Unsupported padded/depth/compressed paths fail with diagnostics; they do not reinterpret bytes.
- Queue execution policy must be explicit. Dedicated transfer queue and graphics queue copy are
  first-class declared strategies; no silent queue fallback.
- RF-10 active strategy may remain single-queue graphics copy until QFOT/barrier execution is
  fully closed. Async transfer unlock requires explicit release/acquire QFOT barriers and waits.
- Upload domains use persistent mapping only when domain coherency allows it; non-coherent memory
  must explicitly flush before GPU reads and invalidate before CPU reads.

### 5.4 Render residency

| Record | Required identity / runtime state |
|---|---|
| `MeshResidencyRecord` | ResourceHandle/Mesh schema generation, geometry compatibility profile, vertex/index buffer handles, submesh ranges, resident bytes, upload ticket, state |
| `TextureResidencyRecord` | ResourceHandle/texture schema generation, format/color-space policy, mip/layer state, texture/sampler handles, bindless/global descriptor state |
| `MaterialResidencyRecord` | material ResourceHandle + selected texture residency handles + StandardPBR policy key + material constant buffer/descriptors |
| `EnvironmentResidencyRecord` | environment ResourceHandle + cubemap/irradiance/prefilter/BRDF LUT residency + params buffer/descriptors + max LOD |
| `RenderResidencyHandle` | index + generation + kind; runtime-only |
| `RenderResidencyState` | `Missing`, `Requested`, `Uploading`, `Resident`, `EvictionRequested`, `Retiring`, `Failed`, `DeviceLost` |
| `RenderResidencyMetrics` | resident counts/bytes by kind, upload bytes, failed requests, descriptor pressure, eviction requests |

Keys can use live Resource handles and schema generation for runtime lookup, but they are not
persistent identity. Persistent identity remains in Resource/Asset/RenderAssets contracts.

### 5.5 Threading and GPU progress

| Contract | Rule |
|---|---|
| `GpuProgressValue` | Monotonic per-device or per-queue GPU progress value returned by RHI submit/copy submission paths. Used for allocation/descriptor/upload/readback/staging retirement. |
| Thread-safe runtime entry points | Allocation tracking, descriptor/bindless allocation, upload request staging/enqueue and retirement enqueue are public thread-safe contracts. |
| Render-owner-only entry points | RHI submit, present, swapchain resize/rebuild and final frame lifecycle advancement remain serialized by the render owner. |

The public runtime contract must not require callers to be on the render thread for allocation,
descriptor or upload staging/enqueue operations. v0 implementation can use coarse locks. The API shape must
allow later per-thread staging sub-allocators and lock-free retirement queues without redesign.

The word `submit` is reserved for render-owner GPU queue submission. Public worker-facing upload
APIs should use verbs such as `StageUpload`, `EnqueueUpload` or equivalent project naming, not
`SubmitUpload`, unless the call is explicitly render-owner-only.

## 6. File targets

### 6.1 New or reworked production files

Expected final layout:

```text
engine/rendering/gpu_runtime/
  CMakeLists.txt
  gpu_allocation.h/.cpp
  gpu_memory_budget.h/.cpp
  gpu_progress.h/.cpp
  gpu_descriptor_allocator.h/.cpp
  gpu_bindless_table.h/.cpp
  gpu_staging_ring.h/.cpp
  gpu_upload_queue.h/.cpp
  gpu_readback_queue.h/.cpp
  gpu_retirement_queue.h/.cpp
  gpu_runtime.h/.cpp
  gpu_runtime_diagnostics.h

engine/rendering/render_residency/
  CMakeLists.txt
  render_residency_handle.h
  render_residency_state.h
  render_residency_manager.h/.cpp
  mesh_residency.h/.cpp
  texture_residency.h/.cpp
  material_residency.h/.cpp
  environment_residency.h/.cpp
  render_residency_metrics.h/.cpp
```

If implementation proves a smaller file split is cleaner, it may consolidate files, but the owner
boundaries above must remain explicit and testable.

### 6.2 Existing files to migrate or delete

| Path | Required RF-10 final state |
|---|---|
| `engine/rendering/gpu_bridge/**` | Migrated into `gpu_runtime` or renamed wholesale. No final `duct_gpu_bridge` public lifecycle target. |
| `engine/rendering/gpu_upload/**` | Remains L4 Resource -> GPU request builder; does not own residency/fence/descriptor policy. |
| `engine/rendering/rhi/**` | Adds backend-neutral backing block, placed resource and monotonic progress contracts without native allocator leakage. |
| `engine/rendering/scene_renderer/gpu_mesh_cache.*` | Deleted or moved/rebuilt as `render_residency/mesh_residency.*`; no scene_renderer ownership remains. |
| `engine/rendering/scene_renderer/gpu_texture_cache.*` | Deleted or moved/rebuilt as `render_residency/texture_residency.*`. |
| `engine/rendering/scene_renderer/gpu_material_cache.*` | Deleted or moved/rebuilt as `render_residency/material_residency.*`. |
| `engine/rendering/scene_renderer/gpu_environment_cache.*` | Deleted or moved/rebuilt as `render_residency/environment_residency.*`. |
| `engine/rendering/scene_renderer/CMakeLists.txt` | Removes GPU cache sources and final dependencies on GPU upload/runtime unless extraction genuinely needs generic diagnostics. |
| `engine/rendering/pipelines/forward/**` | Consumes `duct_render_residency`, not scene_renderer GPU caches. |
| `engine/rendering/render_runtime/**` | Carries required runtime/residency service references through create/frame contexts if needed. |
| `engine/rendering/vulkan/vk_gpu_allocator.*` | Rebuilt as VMA-backed production wrapper. Raw callbacks only allowed in isolated tests or third-party implementation internals. |
| `engine/rendering/d3d12/**` | Adds D3D12MA-backed production allocation wrapper and integrates descriptor/runtime lifetime. |
| `vcpkg.json` | Adds `d3d12-memory-allocator` with Windows support. |
| `engine/rendering/CMakeLists.txt` | Adds new targets, removes final old target. |
| `tools/check_include_boundaries.py` | Adds explicit `duct_gpu_runtime -> duct_rhi` / no `rhi -> gpu_runtime` boundary checks if existing rules do not cover the renamed target. |

### 6.3 Architecture docs to update during implementation

- `docs/architecture/01-core/03b-gpu-resource-bridge.md`
- `docs/architecture/01-core/03a-rendering-rhi.md`
- `docs/architecture/01-core/03d-gpu-upload.md`
- `docs/architecture/01-core/03e-descriptor-bindless.md`
- `docs/architecture/01-core/03g-gpu-memory.md`
- `docs/architecture/01-core/03h-frame-resources-sync.md`
- `docs/architecture/01-core/03c-rendering-scene.md`
- `docs/architecture/01-core/03j-render-runtime.md`
- `docs/architecture/01-core/03k-render-pipeline-forward.md`
- `docs/architecture/01-core/03l-render-assets.md`
- `docs/architecture/CODEBASE_REALITY.md`
- `README.md` if target names, dependency setup or current-state statements change.

Architecture front-matter and generated ArchMap outputs must be regenerated, not hand-edited.

## 7. Implementation batches

### RF-10.0 — RHI GPU progress and backing primitive

This batch is mandatory before allocator/runtime work. It closes the prerequisite that per-frame
fences cannot precisely retire upload chunks, descriptor slots, backing blocks or placed resources.

1. Add backend-neutral `GpuProgressValue` / submit progress reporting to RHI.
2. Ensure Vulkan submit path can expose a monotonic value. Timeline semaphore is the long-term
   target; if the first implementation bridges from existing fences, it must still expose a
   monotonic progress value and state its limitations. A frame-granularity fence bridge is allowed
   only while RF-10 stays single-queue/frame-granular; async transfer, async compute or multi-queue
   retirement requires real timeline-semaphore precision.
3. Ensure D3D12 frame fence path maps to the same backend-neutral progress contract.
4. Add RHI backing block and placed-resource contract:
   - allocate/release backing block;
   - create placed buffer/texture from block + offset;
   - validate alignment, resource kind and aliasing compatibility;
   - require full-write / clear / discard initialization before first use when physical aliasing is
     enabled;
   - return explicit unsupported diagnostics where a backend slice cannot create placed resources yet.
5. Add FrameGraph handoff contract: RF-09 alias plan can request transient physical backing from
   GPU Runtime, which obtains backing/placed resources from RHI. Initial RF-10 may perform
   conservative non-overlap reuse; byte-level physical aliasing remains disabled until hazards,
   aliasing barriers and initialization/discard policy are fully executable.
6. Add map/coherency flags to backing/resource contracts: persistent mapped, flush required,
   invalidate required, non-mappable.

Acceptance:

- `GpuRetirementToken` can be keyed by monotonic progress value, not only frame slot.
- RHI remains the only native allocator owner.
- GPU Runtime can request backing blocks and placed resources without seeing VMA/D3D12MA/native heap
  types.
- Enabling physical aliasing without explicit initialization/discard and aliasing barrier execution
  remains impossible.
- The plan for `03h-frame-resources-sync.md` updates only the implemented progress/retirement
  primitive, not the entire future sync model as fully implemented.

### RF-10.1 — Architecture lock and target plan

1. Add `duct_gpu_runtime` and `duct_render_residency` target definitions in CMake.
2. Decide mechanical migration route for `duct_gpu_bridge`: rename vs new-target-then-delete.
3. Update include boundaries so:
   - `duct_gpu_runtime` depends only on `duct_core` + `duct_rhi`.
   - `duct_render_residency` depends on `duct_gpu_runtime`, `duct_gpu_upload`, `duct_resource`,
     `duct_render_assets`, `duct_rhi`.
   - `duct_scene_renderer` no longer depends on `duct_gpu_upload` or GPU cache owners.
4. Add compile-only skeletal contracts and tests before moving production behavior.
5. Stop if any proposed L2 type requires Resource/Scene dependency.
6. Stop if any proposed GPU Runtime type links VMA/D3D12MA or native allocation APIs.

Acceptance:

- CMake config sees new targets.
- Include boundary script can express the new dependency direction.
- No new public API leaks backend-private allocator types.
- RHI owns native allocator/backing creation; GPU Runtime owns policy/tracking only.

### RF-10.2 — Backend-neutral GPU runtime contracts

1. Implement allocation/domain/descriptor/upload/readback/retirement data types on top of RHI
   resources/backing blocks.
2. Add generation-safe handle utilities for GPU runtime handles.
3. Implement thread-safe public entry points for allocation tracking, descriptor/bindless allocation
   and upload request staging/enqueue. v0 may use coarse locks.
4. Keep `Staged -> Submitted` upload-ticket advancement render-owner-only in frame flush.
5. Define descriptor write concurrency separately from allocation concurrency:
   - allocation/free and distinct-slot updates are public thread-safe entry points;
   - same-slot/table-row updates require runtime serialization, ownership-token validation or caller
     synchronization.
6. Define `DeviceLocalHostVisible`, `DirectWriteDeviceLocalHostVisible` upload path and
   `DeviceAddressable` allocation usage flag as contract shapes even when a backend reports
   setup-time unsupported.
7. Implement diagnostics snapshots with deterministic values suitable for unit tests.
8. Add unit tests for handle generation, stale handle rejection, state transitions and metrics.

Acceptance:

- `GpuAllocationHandle`, `DescriptorAllocation`, `BindlessSlotHandle`, `GpuUploadTicket`,
  `GpuRetirementToken` are runtime-only and non-serializable by design.
- State machines reject illegal transitions with `Result<T>` errors.
- Concurrent public calls are safe under the documented v0 locking policy.
- Same-slot descriptor writes cannot race silently; tests cover serialization/token rejection or
  caller-synchronization diagnostics.

### RF-10.3 — Vulkan VMA-backed production allocator

1. Wire `find_package(VulkanMemoryAllocator CONFIG REQUIRED)`.
2. Link `duct_rhi_vulkan` to `GPUOpen::VulkanMemoryAllocator`.
3. Replace raw allocation policy inside `VulkanGpuAllocator` with a VMA-backed wrapper.
4. Preserve backend-private ownership: VMA headers are included only in Vulkan backend private
   files, not RHI/GPU runtime public headers.
5. Add RHI backing block / placed resource mapping to VMA allocations where Vulkan supports it.
6. Record allocation metadata: debug name, size, domain, resource kind, creation serial, budget class.
7. Add VMA budget/stat sampling where supported; missing optional budget extension becomes explicit
   diagnostic, not invisible zero data.
8. Surface allocator non-preferred-heap placement as a pressure/diagnostic event. VMA may legally
   satisfy a request in a non-preferred heap; RF-10 must not let that become silent performance loss.
9. Detect and expose device-local-host-visible heap support for UMA / ReBAR direct-write paths.
10. Query and expose Vulkan buffer-device-address support for `DeviceAddressable` buffers. Missing
    support fails paths that require AS/RT or device-address access during setup.
11. Keep raw `vkAllocateMemory` only in:
   - third-party VMA internals;
   - isolated migration/unit fixtures that prove the old path is gone from production;
   - backend-private test fakes, never production wrapper code.

Acceptance:

- Vulkan buffer/texture production creation uses VMA-backed wrapper.
- GPU Runtime does not link or include VMA.
- `rg "vkAllocateMemory|vkFreeMemory" engine/rendering/vulkan` shows no production allocation policy
  outside VMA integration boundary or explicitly named test/migration fixture.
- Existing Vulkan resource tests pass after updating expectations.

### RF-10.4 — D3D12 D3D12MA-backed allocator foundation

1. Add `d3d12-memory-allocator` to `vcpkg.json`.
2. Confirm local package config and exported target through configured build tree or a minimal CMake
   probe. The package name is expected to be `D3D12MemoryAllocator`; do not guess target names
   without verification.
3. Wire `duct_rhi_d3d12` to D3D12MA backend-private wrapper.
4. Add RHI backing block / placed resource mapping to D3D12MA where D3D12 resource creation exists.
5. Implement D3D12 allocation metadata aligned with RF-10 domains.
6. Keep D3D12 clear-present public limitations until RF-11, but close allocator ownership now.
7. Add tests that prove production D3D12 resource allocation boundary uses D3D12MA where resource
   creation exists, or setup-time diagnostics where RF-11 resource creation remains intentionally
   unavailable.
8. Surface D3D12MA non-preferred heap / residency-risk placement as a pressure/diagnostic event
   where the backend can observe it.
9. Detect UMA / CPU-visible device-local placement suitability for direct-write paths where D3D12MA
   and adapter properties expose it.
10. Define D3D12 GPU virtual-address support as the backend mapping for `DeviceAddressable` buffers;
    public D3D12 resource/draw execution may remain setup-time unsupported until RF-11.

Acceptance:

- No hand-written D3D12 heap/suballocation manager becomes production path.
- GPU Runtime does not link or include D3D12MA.
- If D3D12MA cannot configure/link, stop and record concrete license/build/platform blocker; do
  not implement a local allocator substitute.

### RF-10.5 — Descriptor allocator and bindless table

1. Replace ad hoc descriptor ownership with a unified descriptor allocator contract.
2. Implement global/frame/transient pools and bindless slot table semantics.
3. Define bindless table capacity policy:
   - setup-declared fixed/preallocated table capacity is the default;
   - exhaustion returns diagnostics with table role/type/capacity/high-water marks;
   - any growable strategy requires explicit safe-point table rebuild/migration, generation bump and
     diagnostics.
4. Define shader-visible bindless layout numbering as a named ShaderSystem/reflection contract:
   RF-10 validates `PipelineLayoutDescriptor` roles and maps them to backend descriptors, but does
   not invent implementation-defined Vulkan set ordinals or D3D12 register spaces.
5. For Vulkan:
   - map global/frame/transient pools to descriptor pool/set allocation strategy;
   - query/enable the full §5.2 bindless baseline feature set required by the selected product
     pipeline;
   - fail setup for bindless-required paths on insufficient feature tier.
6. For D3D12:
   - map descriptors to CBV/SRV/UAV and sampler heaps with generation/fence retirement;
   - require Resource Binding Tier 3 for bindless material/scene tables;
   - keep existing D1 descriptor storage only as migration source, not final allocator.
7. Define the narrow conventionally-bound set for global/per-frame UBO, sampler heap and
   editor/ImGui overlay. Reject attempts to use it as a material/scene fallback renderer.
8. Add sampler cache with deterministic lifetime.
9. Add descriptor exhaustion diagnostics with scope/type/capacity/high-water marks.

Acceptance:

- Descriptor free/reuse waits for retirement.
- Stale generation update/free returns error.
- Descriptor or bindless table exhaustion never binds default descriptors and never silently grows.
- Shader-visible set/space/binding/register numbering is verified against ShaderSystem reflection
  contract, not backend-local implementation choice.
- Missing bindless baseline fails at setup with diagnostics; no parallel bound renderer is created.
- `03e-descriptor-bindless.md` can move from planned design to implemented/v0 reality after docs sync.

### RF-10.6 — Staging ring, upload queue and readback queue

Current RF-10 v0 closure accepts a logical staging-ring budget/retirement model backed by
per-upload synchronous RHI staging buffers. Persistent mapped physical chunks, suballocation,
flush-range reuse, debug-name tracing per chunk, and retire-driven chunk reuse remain RF-10.x
follow-up work.

1. Implement staging ring with alignment, capacity, in-flight byte tracking and retire records.
2. Implement explicit over-budget behavior: fail-with-diagnostic/retry-later by default, no
   worker-thread blocking on GPU retirement and no silent ring growth.
3. Replace immediate upload glue with `GpuUploadTicket` lifecycle.
4. Support both `StagingCopy` and `DirectWriteDeviceLocalHostVisible` upload paths.
5. Support buffer upload, texture upload, mip/layer/cube upload and readback contracts.
6. Track resource/subrange last-use progress values needed by direct-write hazard gating.
7. Add RHI device-limit driven alignment requirements:
   - non-coherent flush/invalidate atom alignment;
   - uniform/storage dynamic offset alignment;
   - buffer copy offset/row alignment;
   - placed/backing resource alignment requirements.
8. Add row/slice layout validation:
   - tightly packed;
   - padded row pitch;
   - block-compressed layout metadata;
   - explicit unsupported for depth/stencil/compressed cases not yet implemented.
9. Add explicit flush/invalidate handling for non-coherent mapped upload/readback domains.
10. Represent queue-family ownership transfer fields in upload tickets/barriers. Active RF-10 may
   remain single-queue copy until QFOT execution is closed.
11. Implement upload failure rollback: target residency does not become `Resident`.
12. Integrate with FrameGraph/RHI copy states where RF-09 model exists; no private cross-pass barrier
   policy hidden in upload code.

Acceptance:

- Upload ticket cannot be observed as ready before GPU completion.
- Logical staging occupancy reuse waits for fence/timeline retirement; physical persistent chunk
  reuse is not claimed by RF-10 v0.
- Staging ring full condition returns diagnostics and retry metadata; worker threads do not wait for
  GPU retirement to free space.
- `DirectWriteDeviceLocalHostVisible` can publish `Resident` after CPU write + required
  flush/visibility without queue submission only for initial upload or resource/subrange updates
  whose last-use progress value is retired.
- Resident direct-write update without a retired last-use progress gate uses `StagingCopy` or a
  per-frame-slot/ring-buffered update path.
- Readback mapped data has explicit lifetime and cannot outlive ticket ownership.
- Non-coherent memory paths explicitly flush/invalidate using RHI device alignment requirements; no
  implicit coherency assumption and no hardcoded alignment.

### RF-10.7 — Typed render residency owner

1. Create `duct_render_residency`.
2. Rebuild mesh residency from current `GpuMeshCache` behavior:
   - use RF-07 geometry validation output;
   - own vertex/index buffer residency;
   - preserve submesh metadata and bounds;
   - expose metrics through `RenderResidencyMetrics`.
3. Rebuild texture residency:
   - consume texture resource schema and render-assets color-space policy;
   - own texture/sampler descriptors/bindless slots;
   - represent mip/layer readiness and failed uploads.
4. Rebuild material residency:
   - material key includes material identity plus selected texture residency handles/policy;
   - StandardPBR explicit nullable texture fallback remains caller/render-assets policy;
   - null/missing/corrupt material remains hard error.
5. Rebuild environment residency:
   - cubemap/irradiance/prefilter/BRDF LUT residency records;
   - inert environment allowed only under explicit policy owned by forward/runtime, not cache fallback.
6. Add device-lost invalidation and explicit shutdown destroy order.

Acceptance:

- `duct_render_residency` owns typed residency records.
- `scene_renderer` includes no GPU cache headers.
- No typed residency cache lives in `duct_render_assets` because render assets are CPU/cook policy only.

### RF-10.8 — Forward pipeline integration and old cache deletion

1. Update `ForwardRenderPipelineInstance` / internal traditional backend to consume
   `RenderResidencyManager`.
2. Move residency service creation to render runtime / pipeline create path, not SceneRenderer.
3. Replace direct calls to `GpuMeshCache`, `GpuTextureCache`, `GpuMaterialCache`, `GpuEnvironmentCache`.
4. Delete old cache files or move their rewritten contents under render residency with new names.
5. Rewrite old cache tests as render residency tests; do not leave old tests passing against deleted
   owner semantics.
6. Update CMake dependencies:
   - `duct_scene_renderer` no longer links `duct_gpu_upload` for cache policy.
   - `duct_render_pipeline_forward` links `duct_render_residency`.
   - application/editor/runtime only see the narrow runtime/pipeline contracts they need.

Acceptance:

- `rg -n "GpuMeshCache|GpuTextureCache|GpuMaterialCache|GpuEnvironmentCache" engine tests`
  finds only deleted-history references or intentional migration notes inside RF-10 docs.
- `duct_scene_renderer` target source list contains no `gpu_*_cache.*`.
- Forward scene path still has explicit hard errors for missing material/environment policy.

### RF-10.9 — Pressure, eviction signals and diagnostics

1. Add memory budget snapshots and pressure levels.
2. Add render residency pressure/eviction request signal.
3. Add descriptor/upload pressure diagnostics.
4. Add non-preferred-heap placement diagnostics and pressure escalation.
5. Ensure L2 GPU runtime does not choose assets to evict.
6. Add split debug/leak reports for RHI committed/backing resource ledger and GPU Runtime
   pool/descriptor/ticket/transient-suballocation ledger.

Acceptance:

- Memory pressure can be tested without a real GPU through deterministic fake budget provider.
- RHI committed-resource leaks and GPU Runtime pool/ticket/descriptor leaks are reported separately.
- Live resource leak/late destroy is visible and points to owner, handle kind and debug name.
- Non-preferred-heap placement is observable through pressure/diagnostic output, not silent success.

### RF-10.10 — Future-proof seams required now

1. Add acceleration structure memory domains, scratch allocation and BLAS/TLAS residency records.
2. Add compaction/readback metadata shapes.
3. Add texture compression profile and block layout metadata.
4. Add streaming mip range and virtual/tiled texture residency handle shapes.
5. Define sparse/tiled binding as an independent future allocation strategy, not a placed-resource
   variant. RF-10 only defines the shape and setup-time unsupported diagnostics.
6. Define buffer-device-address / GPU virtual-address capability shape and `DeviceAddressable`
   usage flag for AS/RT and future GPU-driven paths. RF-10 does not implement RT execution, but it
   must not leave BDA/GPU VA unnamed.
7. Add defrag/relocation seam shape for future backing-block relocation and descriptor rebind.
8. Add setup-time unsupported diagnostics for backends/feature tiers that do not support the path.

Acceptance:

- RF-11 can add DXR/D3D12 resource parity without changing RF-10 memory domains.
- RF-15/RF-16 can consume geometry/texture residency without adding persistent identity hacks.
- Virtual texture work can add sparse/tiled binding without redesigning the placed-resource seam.
- RT/AS and future device-address shader paths can require `DeviceAddressable` buffers without
  redesigning allocation usage flags.

### RF-10.11 — Docs, ArchMap and cleanup closure

1. Update all architecture docs listed in §6.3.
2. Update front-matter:
   - new `gpu-runtime` / `render-residency` modules if implemented as new ArchMap nodes;
   - status changes for descriptor/gpu-memory/frame-sync/gpu-upload/gpu-resource docs;
   - CMake target ownership.
3. Regenerate ArchMap outputs.
4. Update `CODEBASE_REALITY.md` with actual source/test snapshot.
5. Update README dependency/current-status text if target names or dependency setup changed.
6. Remove stale references to deleted `Gpu*Cache` classes and old `duct_gpu_bridge` target.

Acceptance:

- Active docs do not describe deleted cache classes as current owner.
- Generated ArchMap outputs match source front-matter.

## 8. Error handling and logging

All fallible operations return `Result<T>` / `Result<void>` with actionable messages. No bool/null
error surfaces for public GPU runtime/residency operations.

Fail visibly for:

- allocation budget exceeded or allocator setup failure;
- unsupported memory domain or feature-tier mismatch;
- VMA/D3D12MA unavailable in production path;
- descriptor pool/table exhaustion;
- stale descriptor/bindless handle generation;
- upload row pitch / slice pitch / mip / layer / format mismatch;
- upload/copy/barrier failure;
- upload ticket observed before ready;
- readback consumed before GPU retirement or after mapped lifetime ends;
- resource evicted/retired while referenced by active frame;
- device lost after submitted GPU work;
- acceleration-structure scratch/resource retirement before completion;
- streamed/virtual texture tile requested without resident page state;
- scene/forward path requesting missing material/environment without explicit policy.

Logging rules:

- Budget/pressure transitions are `Warn` at warning level, `Error` at critical/failed allocation.
- Stale handle, invalid transition, descriptor exhaustion and upload failure include handle kind,
  generation, debug name and frame serial when available.
- Shutdown with live GPU runtime records is an error; tests may intentionally assert this path.

## 9. Tests

### 9.1 Required test targets

RF-10 must create or update these targets. If current targets are only aliases/custom wrappers, make
their coverage explicit.

```text
duct_test_gpu_runtime
duct_test_gpu_progress
duct_test_gpu_memory
duct_test_descriptor
duct_test_gpu_upload
duct_test_gpu_readback
duct_test_render_residency
duct_test_rhi
duct_test_rhi_backing
duct_test_vulkan_gpu_allocator
duct_test_d3d12_allocator
duct_test_texture_upload
duct_test_gpu_real_model_e2e
```

`duct_test_d3d12_allocator` should exist only when `DUCT_RHI_ENABLE_D3D12=ON`; otherwise D3D12
disabled coverage remains in dispatch/config tests.

### 9.2 Unit coverage

Cover:

- monotonic GPU progress ordering and retirement eligibility;
- RHI backing block / placed-resource validation and unsupported diagnostics;
- allocation desc validation and domain mapping;
- memory budget snapshot read-through from RHI stats and pressure transitions;
- split RHI committed/backing ledger vs GPU Runtime pool/ticket/descriptor ledger diagnostics;
- VMA-backed Vulkan allocation wrapper metadata and release;
- D3D12MA-backed allocator setup/metadata or explicit unavailable diagnostics;
- GPU Runtime does not include/link native allocator headers/libraries directly;
- RHI, Vulkan backend, D3D12 backend and dispatch targets do not include/link GPU Runtime;
- backend allocator non-preferred-heap placement raises diagnostics/pressure signal;
- `DeviceLocalHostVisible` domain detection and direct-write upload path state transitions;
- `DeviceAddressable` allocation usage validates backend BDA/GPU VA capability or returns
  setup-time unsupported diagnostics;
- descriptor global/frame/transient allocation/free/reuse;
- bindless table fixed/preallocated capacity, exhaustion diagnostics and no silent growth;
- bindless layout numbering compatibility with ShaderSystem reflection / `PipelineLayoutDescriptor`;
- bindless slot index+generation lifecycle;
- descriptor write concurrency for distinct slots vs same-slot/table-row updates, plus bind group
  update-vs-retire serialization for the same handle;
- insufficient bindless tier setup failure with named missing features/capabilities;
- descriptor retirement before recycle;
- descriptor exhaustion by scope/type;
- conventionally-bound set cannot be used as general material/scene fallback renderer;
- staging ring allocation/wraparound/in-flight protection;
- staging ring over-budget fail-with-diagnostic / retry-later behavior;
- upload ticket state transitions, including worker-safe `Staged` enqueue and render-owner-only
  `Submitted` advancement;
- no-copy direct-write initial upload from `Staged` to `Resident` after CPU visibility requirements;
- no-copy direct-write resident update is rejected unless the resource/subrange last-use progress
  value is retired;
- fallback from unsafe direct-write resident update to staging-copy or per-frame-slot/ring path;
- upload failure rollback;
- RHI device-limit driven alignment for non-coherent flush/invalidate, dynamic buffer offsets and
  buffer copy offsets/rows;
- non-coherent upload/readback flush/invalidate behavior;
- QFOT fields are represented, while active single-queue strategy rejects hidden async fallback;
- thread-safe public allocation/descriptor/upload staging-enqueue calls under concurrent test load;
- readback ticket lifetime;
- retirement queue delayed release;
- placed/aliased transient backing can be conservatively reused without public redesign, and physical
  aliasing cannot be enabled without initialization/discard/barrier policy;
- device-lost invalidation of pending residency records;
- typed mesh/texture/material/environment residency keys and metrics;
- old cache source ownership removed from `duct_scene_renderer`;
- acceleration-structure scratch/residency metadata;
- texture compression/streaming/virtual texture seam diagnostics.

### 9.3 Integration/GPU coverage

Cover where GPU tests are enabled:

- Vulkan production buffer/texture allocation through VMA-backed path.
- Vulkan RHI progress values retire upload/descriptor/allocation records in order.
- Vulkan UMA/ReBAR-capable adapter path can expose direct-write capability or explicit unsupported
  diagnostics in non-capable environments.
- Vulkan buffer-device-address capability is queried and required for `DeviceAddressable` paths.
- Vulkan texture upload with mip/layer/cube path where supported.
- Forward pipeline still renders via render residency path.
- DamagedHelmet real-model E2E consumes mesh/material/texture/environment residency records.
- D3D12 clear-present still works after allocator/runtime integration.
- D3D12 resource/draw unsupported gates remain explicit until RF-11, but allocator diagnostics exist.
- D3D12 frame fence path maps to the same backend-neutral progress contract.
- D3D12 placed-resource seam shape is present; setup-time unsupported diagnostics are acceptable
  until RF-11 closes resource/draw parity.
- D3D12 GPU virtual-address capability mapping exists for `DeviceAddressable` buffers, while public
  resource/draw execution can remain setup-time unsupported until RF-11.

## 10. Verification commands

Docs-only plan editing does not run these commands. RF-10 implementation must run them or state the
exact blocker.

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_gpu_runtime
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_gpu_progress
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_gpu_memory
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_descriptor
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_gpu_upload
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_gpu_readback
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_render_residency
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_rhi
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_rhi_backing
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_gpu_runtime$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_gpu_progress$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_gpu_memory$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_descriptor$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_gpu_upload$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_gpu_readback$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_render_residency$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_rhi$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_rhi_backing$"
```

GPU gates:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_vulkan_gpu_allocator$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_allocator$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_gpu_upload$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_texture_upload$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_clear$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_gpu_real_model_e2e$"
```

Architecture / hygiene gates:

```powershell
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

Linux portability:

```powershell
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

If `archmap` is not installed as a console script, use:

```powershell
python -m archmap.cli check
python -m archmap.cli generate
python -m archmap.cli check --generated
```

## 11. Acceptance criteria

- `duct_gpu_runtime` or its final chosen name is the only L2 GPU lifecycle owner.
- `duct_render_residency` or its final chosen name owns typed mesh/texture/material/environment
  GPU runtime state.
- `duct_gpu_bridge` does not remain as a second public GPU lifecycle target.
- RHI backend is the only native allocator owner and authoritative allocation/budget ledger owner;
  GPU Runtime owns only its policy/pools/descriptors/tickets/staging/readback/transient tracking.
- RHI exposes backend-neutral committed creation, backing block and placed-resource seams without
  leaking native allocation objects.
- RHI committed resources rely on backend allocator internal suballocation; GPU Runtime suballocates
  only over RHI backing blocks/placed-resource seams.
- `DeviceLocalHostVisible` domain and `DirectWriteDeviceLocalHostVisible` upload path are represented
  for UMA/ReBAR hardware; non-support is explicit diagnostics, not a forced staging-copy contract.
- Staging ring over-budget policy is fail-with-diagnostic/retry-later by default; worker threads do
  not block on GPU retirement and rings do not silently grow.
- `DeviceAddressable` allocation usage and BDA/GPU VA capability are named baseline seams for AS/RT
  and future GPU-driven paths.
- D3D12 placed-resource seam shape exists in the backend-neutral contract; setup-time unsupported is
  acceptable until RF-11 where public D3D12 resource/draw parity is intentionally still open.
- Monotonic GPU progress values key retirement for upload chunks, descriptors, allocations,
  readbacks and placed backing records.
- Fence-bridged progress is accepted only for single-queue/frame-granular RF-10; async/multi-queue
  unlock requires real timeline precision.
- `duct_scene_renderer` no longer compiles final GPU cache policy sources.
- Old `GpuMeshCache`, `GpuTextureCache`, `GpuMaterialCache`, `GpuEnvironmentCache` classes are
  deleted or fully rebuilt under render residency names; no old owner semantics remain.
- Vulkan production allocations go through VMA-backed backend-private wrapper.
- D3D12 production allocations go through D3D12MA-backed backend-private wrapper, or implementation
  stops with an explicit approved blocker record before any replacement allocator is attempted.
- VMA/D3D12MA handles, headers and allocation objects do not appear in public RHI, GPU runtime,
  FrameGraph, render assets, render residency, scene renderer, application, editor or runtime-facing
  contracts.
- Descriptor model includes global/frame/transient pools and bindless slot lifecycle.
- Bindless table capacity is setup-declared fixed/preallocated by default; exhaustion returns
  diagnostics/retry information and cannot silently grow. Any growable policy is explicit safe-point
  rebuild/migration with generation bump.
- Shader-visible bindless table role and set/space/binding/register numbering come from the
  ShaderSystem reflection / `PipelineLayoutDescriptor` contract and are validated by RF-10 runtime.
- Descriptor write concurrency is explicit: distinct owned slots may be updated through thread-safe
  entry points; same-slot/table-row writes require runtime serialization/token validation or caller
  synchronization.
- Descriptor/bindless reuse is fence/timeline retired and generation safe.
- Product scene/GPU-driven bindless baseline is enforced at setup; missing features fail with
  diagnostics instead of creating a fallback renderer.
- The only conventional bound set is the named global/per-frame UBO, sampler and editor/ImGui path.
- Upload/readback ticket state is explicit; no resource becomes resident before GPU completion.
- Public allocation, descriptor/bindless and upload staging/enqueue APIs are thread-safe.
- Upload `Staged -> Submitted` advancement happens only in render-owner frame flush.
- Direct-write upload may move `Staged -> Resident` without queue submit only after CPU
  flush/visibility and only for initial upload or resource/subrange updates whose last-use progress
  value is retired.
- Unsafe direct-write resident update must use `StagingCopy` or a per-frame-slot/ring-buffered
  update path instead of writing bytes that in-flight GPU work can read.
- Submit/present/swapchain lifecycle remains render-owner serialized.
- Non-coherent map paths explicitly flush/invalidate using RHI-reported alignment requirements:
  `nonCoherentAtomSize`, dynamic uniform/storage offset alignment and copy offset/row alignment.
- Physical aliasing cannot be enabled without explicit initialization/discard and aliasing barrier
  execution.
- Queue ownership transfer seam exists; async transfer cannot be enabled without release/acquire
  barriers and waits.
- Memory pressure, descriptor pressure, upload failure, non-preferred-heap placement and device-lost
  diagnostics are visible.
- Texture compression, streaming mip, virtual/tiled texture and acceleration-structure seams are
  explicitly represented or setup-time unsupported with diagnostics.
- Sparse/tiled binding is represented as its own future allocation strategy, not a placed-resource
  variant.
- Forward scene path consumes render residency rather than scene_renderer caches.
- RenderAssets remains CPU/cook-facing and does not store runtime GPU state.
- Resource persistent identity remains Resource/Asset identity; runtime residency handles are not
  serialized.
- GPU targets used by `debug-gpu` carry `gpu` label plus backend/window labels where applicable.
- Architecture docs, generated ArchMap outputs, CODEBASE_REALITY and README are synchronized with
  the implemented state.
- `tools/check_include_boundaries.py` enforces the final L2 DAG: GPU Runtime may depend on RHI, but
  RHI/backends/dispatch may not depend on GPU Runtime.

## 12. Stop conditions

Stop and report instead of continuing if:

- A proposed L2 GPU runtime API needs to include Resource/Scene/ECS types.
- A public/shared contract must mention VMA, D3D12MA, `VkDeviceMemory`, `ID3D12Heap`,
  `D3D12MA::Allocation`, `VmaAllocation`, or backend allocation handles.
- GPU Runtime directly links/includes/calls VMA, D3D12MA, `vkAllocateMemory`, `vkFreeMemory`, or
  D3D12 heap allocation APIs.
- Vulkan VMA integration cannot configure/link/build for concrete license/build/platform reasons.
- D3D12MA integration cannot configure/link/build for concrete license/build/platform reasons.
- Any implementation tries to replace VMA/D3D12MA with a self-rolled allocator.
- GPU Runtime mirrors every committed RHI buffer/texture in a second live-allocation ledger.
- RHI, `duct_rhi_vulkan`, `duct_rhi_d3d12` or `duct_rhi_dispatch` depends on or includes
  `duct_gpu_runtime`.
- Retirement for upload/descriptor/allocation/readback relies only on per-frame fences instead of a
  monotonic GPU progress value.
- Async/multi-queue retirement is implemented on top of a frame-granularity fence bridge instead of
  real timeline precision.
- Any public allocation/descriptor/bindless/upload staging/enqueue entry point is thread-unsafe.
- Same descriptor slot/table row can be concurrently written without runtime serialization,
  ownership-token validation or caller synchronization.
- Bindless table capacity is implementation-defined, silently grows, or can be exhausted without
  table-role/type/capacity diagnostics.
- Shader-visible bindless set/space/binding/register numbering is inferred from backend
  implementation details instead of the ShaderSystem reflection contract.
- Worker-thread upload APIs GPU-submit copy command buffers or move tickets to `Submitted`.
- Direct-write update writes to an already resident resource/subrange without proving the last-use
  progress value has retired, or without falling back to staging-copy/per-frame-slot update.
- UMA/ReBAR/direct-write capable hardware is forced through staging-copy-only public contracts.
- Staging ring over-budget blocks worker threads waiting for GPU retirement or silently grows.
- `DeviceAddressable` usage reaches AS/RT or future GPU-driven paths without explicit BDA/GPU VA
  capability query and setup-time unsupported diagnostics.
- Missing bindless baseline creates a general bound-descriptor fallback renderer.
- The conventionally-bound set is used for material/scene texture fallback instead of its named
  UBO/sampler/editor overlay scope.
- Descriptor exhaustion binds a default descriptor or silently grows without budget diagnostics.
- Backend allocator non-preferred-heap placement is treated as ordinary success without
  pressure/diagnostic visibility.
- Upload failure leaves a ready/resident record.
- Non-coherent map/flush/invalidate requirements are implicit or undocumented.
- Flush/invalidate ranges, dynamic buffer offsets or buffer-copy offsets/rows use hardcoded
  alignments instead of RHI device limits.
- Physical aliasing is enabled without full-write/clear/discard initialization and aliasing barrier
  execution.
- Sparse/tiled binding is modeled as a placed-resource variant instead of an independent future
  allocation strategy.
- Async transfer queue is enabled without explicit queue-family ownership transfer release/acquire
  barriers and waits.
- `WaitIdle()` becomes the regular upload/destruction/descriptor recycle mechanism.
- `scene_renderer` still owns GPU residency cache, descriptor lifetime, upload ticket or fence
  retirement after RF-10.
- Forward pipeline can only be kept working by preserving old cache owners as public compatibility
  paths.
- FrameGraph resource lifetime/barrier requirements cannot be represented without private pass-side
  transitions.
- Device-lost after submitted work cannot poison unsafe residency/retirement state.
- Two plausible architecture directions would create different long-term public contracts and repo
  evidence is insufficient to choose; ask the maintainer.

## 13. Commit slicing recommendation

RF-10 is large enough to split into focused commits, but the branch/batch is not complete until all
acceptance criteria pass.

Recommended sequence:

1. `feat(rhi): add gpu progress and backing resource seams`
2. `build(rendering): add gpu runtime and render residency targets`
3. `feat(rendering): define gpu runtime lifecycle contracts`
4. `feat(vulkan): switch production gpu allocations to vma`
5. `feat(d3d12): add d3d12ma allocator foundation`
6. `feat(rendering): implement descriptor and upload runtime`
7. `feat(rendering): move render residency out of scene renderer`
8. `refactor(rendering): delete legacy scene renderer gpu caches`
9. `test(rendering): cover gpu runtime and render residency contracts`
10. `docs(rendering): sync rf10 gpu runtime architecture`

Do not merge or mark RF-10 complete after an intermediate commit that leaves both old and new
owners active.

## 14. Open questions allowed during implementation

Only these require maintainer input if repo evidence is insufficient:

- Whether the final target name should be `duct_gpu_runtime` or a maintainer-preferred equivalent
  after seeing the concrete CMake/ArchMap diff.
- Whether D3D12MA export target name differs from local port expectation after actual configure.
- Whether the first RHI progress implementation may bridge existing fences while exposing a
  monotonic contract, or must move immediately to Vulkan timeline semaphore internally.
- Whether a newly discovered backend dependency/license/platform blocker justifies changing the
  mature allocator requirement. Default answer is no; stop first.

All routine implementation details, file movement, old code deletion, test rewrite and docs sync are
inside RF-10 scope and do not require further permission once this spec is approved.
