# Batch RF-11.2 — FrameGraph Transient Allocation, Aliasing 与 Residency 加固 Spec

> Status: draft executable spec
> Depends on: RF-11
> Blocks: RF-12
> Scope: FrameGraph transient physical allocation、alias reuse、residency/retirement、memory budget telemetry
> Language: Chinese
>
> Revision note（gap-closure pass）：本 spec 在核实真实 backend 代码之后做了加固。naive plan 中的
> 三处缺陷已被发现，并在下方以显式规则闭合：
> (1) cross-resource aliasing 中的 Vulkan `memoryCompatibilityMask` intersection trap；
> (2) 两个 backend 都没有任何真实的 aliasing barrier；
> (3) 没有持久化的跨帧 transient pool（per-frame churn 不是最终产品行为）。
> compatibility mask 的 backend 语义不得泄漏到 FrameGraph；一个新的 RHI merge query 负责那件事。
> 见 "Backend Contract Facts (verified)" 与 Batch 0。

## Goal And Non-Goals

RF-11.2 把显式保守的 FrameGraph aliasing 技术债转成真实的实现计划。它位于 RF-11 D3D12 resource/draw parity
之后、RF-12 render asset cook/pack/runtime load 之前。RF-11.2 不是 RF-12，并且不得实现 RF-12 的 asset cook
pipeline、asset identity database、pack manifest、bundle mounting、source asset migration 或 cooked render
asset record。

Goals：

- 让 FrameGraph 持有 live graph 资源的 transient texture/buffer physical allocation。
- 通过既有的 RHI backing block / placed buffer / placed texture seam 分配 transient 资源，绝不通过
  backend-private allocator 对象。
- 用一个经过验证的 alias plan 替换当前 `physicalAliasingEnabled=false` 的 conservative-no-reuse plan，
  该 plan 在 lifetime 不重叠时可以复用兼容的 physical backing。
- 把 conservative no-reuse 模式保留为显式 policy，仅用于不支持或被禁用的 physical aliasing，而不是最终
  产品行为。
- 作为前置条件，添加一个真实的 RHI aliasing-barrier 概念（D3D12 aliasing barrier、Vulkan 等价物）：
  FrameGraph 声明 alias hazard，RHI 发出真实 barrier。在该 barrier 存在之前，physical aliasing 不允许 ship。
- 添加一个 RHI 持有的 placed-requirement merge query，计算一组资源能否共享同一个 backing block，若可以
  则给出合并后的 backing requirement。Backend 特定的 `memoryCompatibilityMask` 语义（Vulkan 硬件 type mask
  vs D3D12 domain/family key）必须留在 RHI 内部；FrameGraph 绝不自行解读 mask 位。
- 把 transient physical backing 持有为持久化的跨帧 pool，并对 per-frame-in-flight 做回收，使 steady-state
  帧复用缓存的 backing block 与 placed resource 对象，而不是每帧重新分配它们。Per-frame allocate/free
  churn 是显式拒绝的非最终路径。
- 把 memory budget pressure telemetry 集成到 transient allocation 决策与诊断中。
- 在 `duct_gpu_runtime` 中跟踪 transient allocation，使 split leak report 包含 FrameGraph transient
  suballocation，而无需镜像所有 committed RHI 资源。
- 证明 Vulkan/default 和 D3D12 路径在 transient resource barrier 与 placed resource 上消费同一个
  FrameGraph/RHI contract，且 backend debug/validation layer 启用并保持 clean。

Non-goals：

- 不做 RF-12 asset cook/pack/runtime mount 工作。
- 不做 source asset identity、`AssetId`、`ArtifactId`、`.ductmeta`、`PackManifest`、`EnvironmentAsset`，
  或 tool/cook schema 改动。
- 不做 async compute/copy queue execution，除非 queue ownership transfer 和 timeline waits/signals 已经
  成为真实实现。既有的非空 `FrameGraphQueuePlan::syncPoints` 仍然必须可见地失败。
- 不做 native AS build execution 或 ray tracing renderer。Acceleration-structure resource record 在执行层
  可以仍然 unsupported（如果没有 native AS owner），但它们不得映射到普通 buffer 或 `Common`。
- 不做新的 allocator 实现。VMA/D3D12MA 仍然是 backend-private 的 RHI 实现细节。
- 不做任何在 transient backing allocation 失败时静默创建 committed resource 的 production fallback。

## Current Repo Facts

- `docs/plans/batch-rf-09-framegraph-industrialization-spec.md` 把 transient allocation 和 aliasing 作为
  v1 contract 放行，同时在实际 physical reuse 上保持保守（如果 allocator 语义尚未就绪）。
- `docs/plans/batch-rf-10-gpu-memory-descriptor-upload-residency-spec.md` 闭合了 allocator 边界：RHI 持有
  native allocation 并暴露 backing block / placed resource；GPU Runtime 持有 runtime policy、tracking、
  descriptor、ticket 与 transient suballocation diagnostic。
- `docs/plans/batch-rf-11-d3d12-resource-draw-parity-spec.md` 记录 D3D12 现已消费 public
  resource/copy/draw、D3D12MA 支撑的 committed/backing/placed resource、`TransitionResources`，以及当前
  Forward 路径的 FrameGraph texture/buffer barrier。
- `docs/plans/batch-rf-12-render-asset-cook-pipeline-spec.md` 是关于 shader/material/mesh/environment cook、
  project asset database、pack/runtime load closure 与 identity-domain 规则的。RF-11.2 不得与之重叠。
- `docs/architecture/01-core/03a-rendering-rhi.md` 声明 FrameGraph 当前持有 lifetime/state/barrier/queue/
  culling/debug/history/AS-scratch contract 与保守 alias plan，而真实 GPU allocator/physical aliasing 留到
  后续 batch。
- `docs/architecture/01-core/03g-gpu-memory.md` 声明 public RHI 已有 `RhiBackingBlockHandle`、backing block
desc、placed buffer/texture desc、budget snapshot，以及 split RHI/GPU Runtime leak report；FrameGraph 当前
  不分配真实 transient 资源、不做 alias。
- `docs/architecture/01-core/03h-frame-resources-sync.md` 声明当前 GPU progress 是单调 fence bridge，而非完整
  multi-queue timeline 精度；普通资源复用必须使用已记录的 GPU progress，而不是 `WaitIdle()`。
- `engine/rendering/frame_graph/frame_graph.h` 仍把 `FrameGraphBuilder::CreateTexture` 文档化为仅做
  descriptor/lifetime 校验：physical allocation 是未来 FrameGraph/GPU allocator 工作。
- `engine/rendering/frame_graph/frame_graph_compile_plan.h` 定义了 `FrameGraphAliasPlan`、
  `FrameGraphTransientAllocation` 与 `FrameGraphResourceRecord`，但 transient record 当前不携带任何 physical
  backing handle。
- `engine/rendering/frame_graph/frame_graph_compile_plan.cpp::AnalyzeAliasPlan()` 设置
  `physicalAliasingEnabled = false`，policy 为
  `conservative-no-reuse: RF-10 owns physical GPU allocator and alias reuse`，并对每个 transient 资源做一次非
  aliasing 分配。作为显式 RF-11 debt 这是可接受的，但它不是最终产品行为。
- `engine/rendering/frame_graph/frame_graph.cpp::ResolveBarrierDesc()` 与
  `ExecuteContext::ResolveTexture/ResolveBuffer()` 当前对 transient 资源会失败，因为没有 physical
  texture/buffer handle。
- `engine/rendering/rhi/rhi_device.h` 暴露 backend-neutral 的 placed-resource requirement query：
  `RHIDevice::GetPlacedBufferRequirements(const BufferDesc&, GpuMemoryDomain)` 和
  `GetPlacedTextureRequirements(const TextureDesc&, GpuMemoryDomain)`。这些 query 返回
  `RhiPlacedResourceRequirements`，包含 resource kind、required allocation size/alignment、
  `memoryCompatibilityMask`、compatible domain、mapping coherency 与 budget class。Vulkan 从临时
  `VkBuffer`/`VkImage` memory requirements 推导这些值；D3D12 从 `ID3D12Device::GetResourceAllocationInfo`
  推导。FrameGraph transient allocation 必须消费此 public query，而不是读取 backend-private allocator
  状态，也不得从维度/device-limit 常量推导 requirement。
- `engine/rendering/rhi/rhi_resource_desc.h` 暴露 `RhiBackingBlockDesc`、`RhiPlacedBufferDesc`、
  `RhiPlacedTextureDesc`、`RhiPlacedResourceInitialization` 与 `physicalAliasingEnabled`。Validation 会因
  `Uninitialized` 拒绝 physical aliasing。
- `engine/rendering/gpu_runtime/gpu_runtime.h` 通过
  `GpuAllocationResourceKind::{PlacedTransientBuffer, PlacedTransientTexture}`、
  `GpuAllocationUsage::TransientAliasable`、`GpuAllocationStrategy::BackingBlockPlaced`、
  `GpuAllocationDesc::backingBlock`、`backingOffset`、budget snapshot、pressure diagnostic 与 transient
  suballocation leak report 暴露 transient runtime allocation record。
- `tests/unit/rendering/test_frame_graph.cpp` 当前有这些 debt-lock 测试，精确名称：
  `TransientAliasPlanIsConservativeUntilGpuAllocatorOwnsReuse`（断言 `physicalAliasingEnabled==false` 且每个
  transient 对应一次非 aliasing 分配），
  `ExecuteRejectsLiveTransientTextureBarrierWithoutPhysicalResource`（Execute 失败，信息含 "physical texture"），
  `TransientBufferBarrierFailsExplicitlyWhenPhysicalBackingIsAbsent`（信息含 "physical buffer handle"），以及
  `AccelerationStructureBarrierFailsExplicitlyWhenPhysicalBackingIsAbsent`（信息含
  "physical acceleration-structure handle"）。这些是当前 debt lock，不是最终验收，RF-11.2 必须把它们转成
  正向覆盖或显式 disabled-policy 断言。
- 失败来源是 `frame_graph.cpp::ResolveBarrierDesc()`（约 110-175）与
  `ExecuteContext::ResolveTexture/ResolveBuffer`（约 231-305），当 `record->texture/buffer` 未 `IsValid()`
  时返回 `ErrorCode::InvalidData`。Physicalization 必须填充这些 handle，使这些路径停止失败。
- CMake 已注册的相关附近 target：`duct_test_frame_graph`、`duct_test_rhi_backing`、`duct_test_gpu_runtime` 与
  `duct_test_d3d12_frame_graph_barriers`。

## Backend Contract Facts (verified against code)

这些是通过阅读 backend、而非 prose doc 验证的。它们正是下方 gap-closure 规则存在的原因。若其中任何一项发生
漂移，编码前重新验证。

- `memoryCompatibilityMask` 在两个 backend 上并不是同一种值：
  - Vulkan 设置真实的硬件 `VkMemoryRequirements.memoryTypeBits` —— 一个 multi-bit mask，覆盖资源支持的所有
    memory type（`vk_resource_manager.cpp` 约 329/378）。
  - D3D12 不再硬编码 `0x1`。它计算一个合成的单比特 domain/family key
    `1u << (domain * kD3D12PlacedResourceFamilyCount + family)`，family = buffer:0 / non-RT-DS texture:1 /
    RT-DS texture:2（`D3D12PlacedResourceCompatibilityMask` + `D3D12PlacedResourceFamily`，
    `d3d12_gpu_allocator.cpp` 约 157-181/420-444；从 `d3d12_device.cpp` 约 2792/2830 调用）。
  - 因此 FrameGraph 必须把 mask 当作 opaque 且 per-backend 对待。在上层解读 mask 位是一个跨 backend 正确性
    trap，违反 "no backend-private state in FrameGraph" 边界。
- Cross-resource intersection trap（Vulkan）：`AllocateBackingBlock` 把 desc `memoryTypeBits` 透传给 VMA，
  VMA 在 mask 内部挑选一个具体 memory type。`ValidatePlacedCommon` 只检查
  `(backing.memoryTypeBits & desc.memoryTypeBits) != 0`（`rhi_resource_desc.h` 约 790）。第二个被 alias 的资源，
  如果其 mask 与 backing mask 相交却排除了实际选中的具体 type，会通过 validation 却被绑定到不支持的 memory
  type。Per-resource RHI 检查不足以作为 aliasing 的安全闸；planner 必须从所有 co-aliased mask 的 AND 构建
  backing block，并拒绝空交集的 group。
- 两个 backend 当前均不存在 aliasing barrier。`TransitionResources` 在 D3D12 上只发出
  `D3D12_RESOURCE_BARRIER_TYPE_TRANSITION`/`_UAV`，在 Vulkan 上只发出 layout/memory barrier。D3D12 在跨 reuse
  边界共享 heap memory 的 placed resource 之间需要 aliasing barrier；缺少它，被 alias 的内容在 GPU 上会
  损坏。这是硬性 RHI 前置条件，不是 FrameGraph-only 的诊断。
- 不存在跨帧 transient pool。`ReleaseBackingBlock` 调用 `vmaFreeMemory` 并把 record 归还到 free list
  （`vk_resource_manager.cpp` 约 558）；retirement bucket 仅是 per-frame-in-flight destruction defer。引擎侧
  不存在可复用 transient heap 的 ring。Naive plan 会在每一帧创建全新的 `VkImage`/`VkBuffer`/
  `ID3D12Resource` 对象与 backing record。
- D3D12 heap-tier 安全当前是隐式的：因为 buffer/non-RT-DS/RT-DS 拥有不同 family key，跨 family aliasing 的
  AND 折叠为零并被自动拒绝，这相当于 Tier-1 安全。这种保守是有意的。放松它（例如在 Tier 2 上共享
  buffer+texture heap）需要先做一次真实的 `D3D12_FEATURE_D3D12_OPTIONS.ResourceHeapTier` query。
- `mappingCoherency` 在两个 backend 上都从 `GpuMemoryDomain` 推导，而不是真实 memory property；query 路径
  永远不会产生其 `ExplicitFlushRequired`/`ExplicitInvalidateRequired` 值。这里它不承重（transient
  device-local backing 永远是 `NonMappable`），但不要基于 query 路径中这两个 enum 值构建新逻辑。

## Architecture Decision

FrameGraph 成为 transient frame resource physicalization 的 owner，而 RHI 仍然是唯一的 native allocator
owner、GPU Runtime 仍然是 runtime tracking/diagnostics owner。一个持久化的 transient pool，由产品/runtime
层（生命周期跨过单帧）持有，缓存 backing block 与 placed resource 对象跨 frame-in-flight，使 steady-state
帧回收而非重新分配。

Real product path：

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

Hard owner 边界：

- `duct_frame_graph` 可以依赖 `duct_rhi`，但不得在其 public API 中暴露 `GpuRuntime` 具体类型，也不得新增对
  `duct_gpu_runtime` 的硬性 CMake 依赖。
- FrameGraph 以 backend-neutral 方式定义 transient plan 和一个窄的 physicalization/ledger-sink context。
  已经同时持有这两个服务的产品 owner（例如 RenderRuntime 或 Forward runtime adapter）把该 context 桥接到
  `GpuRuntime` 跟踪。
- 持久化 transient pool 的实现在一个小型可复用模块
  `engine/rendering/render_transient_runtime/`（`duct_render_transient_runtime`，链接
  `duct_frame_graph duct_rhi duct_gpu_runtime`），以便 Deferred/shadow/postprocess/capture pipeline 之后复用。
  `ForwardRenderPipelineInstance` 持有它一个实例（不把 pool 代码 inline 到 `traditional_geometry_backend.cpp`）。
  它不被 FrameGraph 持有，也不被 `RenderFrameLifecycle` 持有 —— 见 "Resolved Ownership Decision"。FrameGraph 保持
  poolless，pool 作为 `Physicalize` 的输入传入；`RenderFrameLifecycle` 仅提供 slot ring 与 retirement timing。
- Application 层 frame driver 必须通过既有 render-path/lifecycle 抽象上的 NEUTRAL interface 接入 physicalization，
  绝不 cast 到 `ForwardRenderPipelineInstance`。在 render-path（或它实现的一个 physicalization-provider
  interface）上定义：
  `PhysicalizeFrameGraph(FrameGraph&, rhi::RHIDevice&, const RenderFrameResourceContext&) -> Result<void>`、
  `SubmitPhysicalizedFrame(const RenderFrameResourceContext&, rhi::GpuRetirementToken) -> Result<void>`，以及
  `AbortPhysicalizedFrame(const RenderFrameResourceContext&) noexcept -> void`。Forward 路径实现它们并在背后持有
  pool。`RenderOneFrame()` 仅检测并调用该 hook，保留 RF-00 的 render-runtime/pipeline 抽象。
- Backend `memoryCompatibilityMask` 语义留在 RHI 内。FrameGraph 只从 backend-neutral desc 字段（kind、format、
  dimension、usage、sample、domain、initialization policy）构建 alias group，并询问 RHI `MergePlacedRequirements`
  一个 group 能否共享同一 backing block。FrameGraph 永不读取或按位解读 mask。
- RHI/backends/dispatch 不得依赖 `duct_frame_graph` 或 `duct_gpu_runtime`。
- RHI backends 只通过 backend-private VMA/D3D12MA wrapper 分配 native memory。
- FrameGraph 不得 include `engine/rendering/vulkan/**` 或 `engine/rendering/d3d12/**`。
- GPU Runtime 不得直接分配 native memory，也不得镜像所有 committed RHI 资源。它仅跟踪 transient
  suballocation 与 runtime-owned record。
- Render asset identity、Resource layer asset identity 与 residency handle 仍在本 batch 之外。Transient
  handle 是 per-frame runtime 状态，永远不得成为持久 identity。Pool 的 reuse key 从 resource desc + alias slot
  派生，决不来自 asset identity。

State machine（帧内的每个 transient 资源）：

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

Hard invariant：

- 一个被 pass 使用的 live transient 资源，在执行到达该 pass 之前必须具有有效 placed RHI handle。
- Alias reuse 合法当且仅当：lifetime（culling 之后计算）不重叠、resource kind/domain/alignment/format/
  usage/sample 按 RHI merge 兼容，并且 alias 取得后的第一次使用是 full overwrite、clear 或显式 discard。
- 一个 alias group 的 backing block 必须同时满足每个成员的 placed requirement。合并后的 memory
  compatibility 是所有成员 mask 的交集；交集为空的 group 必须被拒绝并拆分。RHI per-resource `& != 0` 检查
  不够，不得作为 aliasing 安全闸被依赖。
- 每一次跨资源复用 backing range 必须在新资源首次使用之前发出真实 RHI aliasing barrier。仅靠
  compile/debug record 不满足此 invariant。
- Steady-state 帧必须复用 pooled backing block 与 placed resource 对象。在后续帧为不变的 transient 资源
  创建新 backing block 或 placed resource 是缺陷，不是可接受的 fallback。
- Pooled backing 仅在先前占用者的 GPU progress 被 retire 后才能用于新帧的资源。slot 在其先前内容仍在
  in-flight 时绝不得发出。
- Budget pressure 可以选择更严格的 alias-reuse packing 或拒绝 transient allocation，但不得静默禁用必需的
  pass、绑定 dummy 资源、降低输出质量，或切换到 committed fallback 资源。
- Queue sync point 在 async queue scheduling 成为真实实现之前仍是显式 unsupported execution。
- 提交后发生 device-lost 会毒化 transient retirement 状态与受影响的 pool slot；在能证明 retirement 之前，
  任何 backing block 都不得被复用。

## Verified Interface Contract (as of this spec)

以下是实现绑定所依据的真实当前 signature，已从代码核实。严格绑定到这些；不要发明平行 API。行号会漂移，
所以重新 grep symbol，不要 grep 行号。

RHI device（`engine/rendering/rhi/rhi_device.h`，`RHIDevice` 是纯虚 ABC）：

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

Barrier 位于 COMMAND LIST 上，而不是 device 上
（`engine/rendering/rhi/rhi_command_list.h`、`rhi_rendering.h`）：

```cpp
virtual auto TransitionResources(std::span<const ResourceBarrierDesc>) -> Result<void> = 0;
enum class ResourceBarrierKind : std::uint8_t { Texture, Buffer, AccelerationStructure };
// ResourceBarrierDesc { kind; RenderingAttachmentTarget texture; TextureSubresourceRange textureRange;
//   BufferHandle buffer; AccelerationStructureHandle accelerationStructure; ResourceState before, after;
//   const char* debugName; }
```

新的 aliasing barrier（Batch 0）以单一选定的设计扩展这一集合（没有 "or"）：
`ResourceBarrierKind::Aliasing` 加上并列的 `ResourceAliasingBarrierDesc`，经由同一条 `TransitionResources`
提交路径传递 —— 不要复用 `before`/`after` `ResourceState` 字段（aliasing 表达的是 memory-reuse hazard，
不是 state 转换），也不要添加独立的 device 方法：

```cpp
enum class ResourceBarrierKind : std::uint8_t { Texture, Buffer, AccelerationStructure, Aliasing };
struct ResourceAliasingBarrierDesc {
    RhiBackingBlockHandle backingBlock;
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
    // "before" = 正在退出该内存的资源（首次从 pool 取得时可为 invalid）；
    // "after"  = 接管该 range 的资源。Handle 是 placed Texture/Buffer 的 identifier。
    RhiAliasedResourceRef before;  // invalid-allowed
    RhiAliasedResourceRef after;
    const char* debugName = nullptr;
};
```

`TransitionResources` 接受 variant batch 或并列的 aliasing-barrier span；选择适合既有 signature 的
variant/sibling-span 形式并在 Batch 0 中声明 —— 但 descriptor 是 `ResourceAliasingBarrierDesc`，已拍板。

GPU Runtime（`engine/rendering/gpu_runtime/gpu_runtime.h`）—— 跟踪/budget owner，不是 device：

```cpp
explicit GpuRuntime(const GpuRuntimeCreateDesc&); // GpuRuntimeCreateDesc { rhi::RHIDevice* device; ...
                                                  //   std::function<rhi::GpuMemoryBudgetSnapshot()> budgetProvider; }
[[nodiscard]] auto TrackAllocation(const GpuAllocationDesc&) -> Result<GpuAllocationHandle>;
[[nodiscard]] auto ReleaseAllocation(GpuAllocationHandle, rhi::GpuRetirementToken) -> Result<void>;
[[nodiscard]] auto CaptureMemoryBudgetSnapshot() const -> rhi::GpuMemoryBudgetSnapshot; // <-- 在这里，不在 RHIDevice
[[nodiscard]] auto CaptureLeakReport() const -> GpuRuntimeLeakReport; // has .transientSuballocations, .HasLeaks()
// GpuAllocationDesc { size; alignment; domain; GpuAllocationUsage usage; GpuAllocationResourceKind resourceKind;
//   GpuAllocationStrategy allocationStrategy; budgetClass; RhiBackingBlockHandle backingBlock; backingOffset; debugName; }
```

Retirement 是一个真实的状态机，要镜像它 —— 不要 eagerly 释放：
`ReleaseAllocation(handle, token)` 把 record 移到 `Retiring`；稍后的一次 `CollectRetired` pass 只在
`device->IsGpuProgressRetired(token.progress)` 为 true 时才释放它，然后自增 `handle.generation`
（`gpu_runtime_retirement.cpp` 约 92-137；`AllocationRecordState { Free, Live, Retiring }`）。
`GpuRetirementToken { GpuQueueClass queue; GpuProgressValue progress; std::uint64_t frameSerial; }`。

下方的 placed-requirement query 在当前 tree 中是已验证存在的（由 commit `9c12c788 feat(rhi): expose placed
resource requirements` 添加，也正是本 spec 所 credit 的 RF-11.2 prep 工作）。不要把它们计划为新工作，也不得
视为不存在 —— 怀疑前先重新 grep `GetPlacedBufferRequirements`。只有 `MergePlacedRequirements` 与 aliasing barrier
才是真正新的（Batch 0）。

FrameGraph（`engine/rendering/frame_graph/frame_graph.h`）—— 当前 API：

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

FrameGraph —— 计划中的阶段拆分（本 batch）。`Compile()` 必须保持纯 CPU（无 device、无 budget query），因此
依赖 device 的 planning 与 allocation 是独立且显式的步骤：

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

（方法名是示意性的；绑定到实际加入的 symbol，但要保留边界：Compile device-free、planning device-read-only、
Physicalize 仅做 allocation、Execute 把 physicalization 作为显式参数接收 —— 没有 "or"。）

`duct_frame_graph` 当前只链接 `duct_core duct_rhi`（见其 `CMakeLists.txt`），不含 `duct_gpu_runtime`。保持
不变；pool 与 GpuRuntime bridge 位于产品/runtime 层。

Test mock（`tests/shared/rendering/mock_rhi_device.h`、`class MockDevice final : public RHIDevice`）：

- `GetPlacedBufferRequirements`/`GetPlacedTextureRequirements` 返回硬编码的
  `memoryCompatibilityMask = 0x1`。这是关键测试危险点：针对今天 mock 写出的 naive intersection-trap 单元测试是
  空洞的，因为每个资源报告的都是相同的 mask。Batch 0 必须扩展 mock，使 requirement mask 可按资源配置，然后
  任何 aliasing 测试才能有意义。
- 失败注入已存在：`SetFailNextCreateBuffer(bool)`、`SetFailCreateOnCall(size_t N)`、
  `SetDeviceLimits(RHIDeviceLimits)`。使用 `SetFailCreateOnCall(N)` 强制在 physicalization 中途失败，用于
  rollback/leak 测试。对 backing-block 与 placed-texture 失败点做等价扩展。

## Batches

Milestone 分组（为了可 review 的切片 —— 每个 milestone 独立可 ship、可 review；不要 land 一个 5k 行的
mega-change）。下方 batch 映射到四个 milestone：

- **RF-11.2A —— RHI 前置条件**：Batch 0A（merge query）+ Batch 0B（aliasing barrier）+ mock 支持 + backend
  smoke。Requirement query 已存在；不属于本工作。
- **RF-11.2B —— FrameGraph 逻辑 physicalization plan**：Batch 1（contract/data model）+ Batch 2（CPU
  planner）。纯 CPU / device-read-only planning；不创建 GPU 资源。
- **RF-11.2C —— Pool + physicalization**：Batch 3（`TransientResourcePool` + `Physicalize` + GpuRuntime
  ledger + 两帧复用）+ Batch 4（alias initialization + 发出 barrier + rollback）。
- **RF-11.2D —— 产品接入 + gate**：Batch 5（neutral hook 接线、Forward 路径）+ Batch 6（诊断、validation-clean 的
  GPU aliasing gate、文档同步）。

### Batch 0 - RHI Prerequisites: Merge Query And Aliasing Barrier

关于已有代码的说明：`GetPlacedBufferRequirements`/`GetPlacedTextureRequirements` 与
`RhiPlacedResourceRequirements` 已存在（commit `9c12c788`）。本 batch 不重新添加它们。两项真正新的能力是
merge query（0A）与 aliasing barrier（0B）；二者今天均缺失（已核实），并且没有它们 physical aliasing 就不可能是
正确的。它们首先 land 在 `duct_rhi` 与 backend 内部，先于 FrameGraph 尝试 alias，从而把 backend 语义保持出
FrameGraph。拆成 0A/0B 是为了各自可独立 review。

#### Batch 0A - Placed-Requirement Merge Query

Tasks：

- 添加 `RHIDevice::MergePlacedRequirements(std::span<const RhiPlacedResourceRequirements>)
  -> Result<RhiMergedBackingRequirement>`。它回答：这些资源能否共享同一 backing block；若可以，什么样的
  backing size/alignment/compatibility 能同时满足它们全部。Vulkan 实现取硬件 `memoryTypeBits` 的 AND，空交集则
  拒绝；D3D12 实现要求 domain/family key 完全相同，不一致则拒绝。FrameGraph 只消费合并后的结果，从不检查
  mask 位。
- 合并后的 backing requirement 携带取交集后的 memory compatibility、max alignment 与 max required size，使
  同一个 backing block 对该 group 的每个成员都有效。
- 扩展 `tests/shared/rendering/mock_rhi_device.h`，使 per-resource requirement mask 可配置（今天两个
  placed-requirement query 返回硬编码 `memoryCompatibilityMask = 0x1`，使任何 intersection-trap 测试变空洞）。
  添加确定性的 merge query mock 实现，以及针对 `AllocateBackingBlock` 和 `CreatePlacedTexture` 的失败注入，镜像
  既有 `SetFailCreateOnCall`。

#### Batch 0B - Aliasing Barrier（executable 语义，而非诊断字符串）

Tasks：

- 添加 `ResourceBarrierKind::Aliasing` + `ResourceAliasingBarrierDesc`（见 Verified Interface Contract），
  经由既有的 `TransitionResources` 提交路径传递。不要复用 `before`/`after` `ResourceState`；不要添加独立的
  device 方法。这是单一敲定的设计，没有 "or"。
- D3D12：在 after-resource 首次使用之前，发出 `D3D12_RESOURCE_BARRIER_TYPE_ALIASING`，其中 `pResourceBefore` =
  退出资源的对象（首次从 pool 取得时允许 nullptr），`pResourceAfter` = 接管该 range 的资源。
- Vulkan，executable 级别（不要停留在 "layout/undefined + memory dependency"）：
  - image after-resource：`VkImageMemoryBarrier2`，`oldLayout = VK_IMAGE_LAYOUT_UNDEFINED`，`srcStage/srcAccess` =
    before-resource 上一次写作用域，`dstStage/dstAccess` = after-resource 首次使用作用域，覆盖全部 subresource
    range。
  - buffer after-resource：`VkBufferMemoryBarrier2`（或一个 global `VkMemoryBarrier2`）覆盖 before-resource 上一次
    写作用域 -> after-resource 首次使用作用域，作用于共享 range。
  - 如果没有 before-resource（全新 slot），仍然将 after image 从 `UNDEFINED` 转换，带首次使用
    `dstStage/dstAccess`。
  - queue-family ownership transfer 仍为 UNSUPPORTED：若 alias pair 跨 queue family 或涉及 queue sync point，
    可见地失败（与既有 `syncPoints` policy 一致）。
- 扩展 FrameGraph -> RHI 提交路径，使 aliasing barrier 可针对特定 backing range / 资源 pair 被请求，而不把
  backend 类型向上泄漏。
- 扩展 mock 以确定性记录 aliasing barrier（用于顺序断言）；不得静默 no-op。

Acceptance：

- (0A) `duct_test_rhi_backing`（或同级 target）证明 `MergePlacedRequirements` 拒绝 Vulkan mask 空交集与不匹配的
  D3D12 family key，并以正确的 merged size/alignment/compatibility 接受一个兼容 group。mock 以互不相同的
  per-resource mask 驱动，使拒绝路径真实被触发（而不是所有都是 `0x1`）。
- (0B) 一个 backend 测试证明两个 placed 资源跨 reuse 边界共享 backing range 时 aliasing barrier 确实被发出
  （D3D12 debug layer clean；Vulkan validation clean），before/after 作用域按规范接线。Mock 记录 barrier，使顺序
  断言（alias barrier 在 after-resource 首次使用之前）可在无 GPU 下运行。
- (0B) alias pair 跨 queue family / queue sync point 时，可见地失败，而不是发出不健全的 barrier。
- Mock/test device 确定性地实现 merge query 与 aliasing barrier，或返回显式 unsupported 诊断；绝不静默 no-op
  the aliasing barrier。

Debug-layer observability（适用于此处及 Batch 5 中每一个触及 aliasing 的 GPU gate）：

- D3D12：在测试前 clear `ID3D12InfoQueue`，过后 drain；任何 severity 为 ERROR 或 CORRUPTION 的消息都会使测试失败。
- Vulkan：安装一个统计消息数的 validation messenger；断言测试后 error/warning 计数为 0。
- 如果运行器上 validation/debug layer 不可用，aliasing gate 失败（而非被跳过）—— 没有 validation 的 green
  运行不计为覆盖。

### Batch 1 - Contract And Data Model

为 physical transient allocation 更新 RHI 与 FrameGraph 的 public/internal contract，但还不执行 GPU allocation。

Tasks：

- RF-11.2 prep 已经添加了 backend-neutral 的 placed-resource requirement query：
  `RHIDevice::GetPlacedBufferRequirements(const BufferDesc&, GpuMemoryDomain)` 和
  `RHIDevice::GetPlacedTextureRequirements(const TextureDesc&, GpuMemoryDomain)`。它们返回 public
  `RhiPlacedResourceRequirements`，包含 required allocation size、required allocation alignment、memory
  compatibility mask、resource kind、compatible domain、mapping coherency 与 budget-class 指引。
- Vulkan 与 D3D12 的 requirement query 从真实 backend API 实现。Mock/test device 返回确定性值或显式 unsupported
  诊断；不从 test 常量推测 production alignment。
- 用这些 requirement 填充 `RhiBackingBlockDesc`、`RhiPlacedBufferDesc` 与 `RhiPlacedTextureDesc`；不要在 FrameGraph
  中从 texture 维度或通用 device limit 推导 required size/alignment/memory type。
- 扩展 `FrameGraphTransientAllocation`（LOGICAL plan，不含 device handle）为：resource、allocation index、
  backing block group/index、offset、size、alignment、resource kind、budget class、compatibility key（opaque
  RHI token）、initialization policy、alias group 与 first-use initialization proof。它不携带任何
  `TextureHandle`/`BufferHandle` —— logical plan 保持 device-free 且在 `Compile()` 之后不可变。Physical handle 仅存在
  于由 `Physicalize()` 产生的独立 `FrameGraphPhysicalization` 对象中（一份 `resourceHandle -> Texture/BufferHandle`
  映射表 + alias-barrier 列表 + rollback ledger）。这是敲定的拆分，不是 “handle 字段或 reference” 的二选一。
- 扩展 `FrameGraphAliasPlan`，用 mode/policy enum 替代仅有的自由格式字符串：
  conservative no-reuse、alias reuse 因 capability/budget 被禁用、physical aliasing 启用。
- 添加一个 `FrameGraphTransientAllocationDesc` 或等价内部 descriptor，把 `FrameGraphResourceRecord` 映射到 RHI
  `TextureDesc`/`BufferDesc`、RHI placed kind、budget class、domain `TransientFrame` 与 GPU Runtime 跟踪字段。
- 仅对 backend-neutral desc 字段添加显式兼容规则：texture vs buffer、format、dimension、usage flag、memory
  usage/domain、alignment、sample 与 initialization policy。Memory-type 兼容性不在 FrameGraph 中判定：FrameGraph
  收集每个候选的 `RhiPlacedResourceRequirements` 并把 “这些资源能否共享 backing block” 的决策委托给
  `RHIDevice::MergePlacedRequirements`（Batch 0）。存放在 allocation 上的 `compatibility key` 是来自 RHI 的 opaque
  token，不是 FrameGraph 解读的 mask。
- 为 alias group、backing block、offset、physical handle、budget class 与拒绝原因添加 debug dump 输出。

Acceptance：

- `duct_test_rhi_resource_desc`、`duct_test_rhi_backing` 及 backend 焦点的 RHI 测试覆盖新的 requirement 值，并拒绝
  size/alignment/memory type 为零的结果。
- `duct_test_frame_graph` 能够断言新的 alias plan 形状，且不需要 live GPU。
- 旧的 conservative 测试被替换或重命名，验证 disabled-policy 诊断，而非最终 no-reuse 行为。

### Batch 2 - CPU Planner: Packing, Compatibility, And Budget Decisions

在 post-cull lifetime interval 之上实现仅 CPU 的 allocation planning。

Tasks：

- 从 `FrameGraphResourceLifetimeInterval` 计算 alias group，反映 FINAL 执行 pass 顺序。Lifetime interval 必须在
  culling 后重算；被 cull 掉的 pass 不得扩展或拆分一个资源的 interval。在 compile pipeline 中显式声明 culling
  -> interval 的顺序。
- 明确指定 packing 算法，不要留作 “deterministic order”：把 transient 资源按 lifetime interval 排序
  （first-use 递增，然后 size 递减，然后 handle 作稳定纤维），运行一个贪心线性扫描 placement，把每个资源分配给首个
  其当前占用者 interval 已结束、且 RHI merge 接受该并集的 backing range。这是贪心而非最优；记录这点以便未来优化器在
  同一 plan 形状后面替换它。
- 仅当 interval 不重叠且 `RHIDevice::MergePlacedRequirements` 接受合并 group 时复用 backing range
  （Vulkan 空交集或 D3D12 family key 不匹配 => 拆分为新 backing block，并记录原因）。
- 确定性 packing 顺序与稳定 tie-break，使测试可复现运行间一致。
- 在 FrameGraph compile/physicalization context 中添加 policy 旋钮：enable/disable aliasing、transient budget
  byte、debug-name 前缀。
- 消费 `GpuRuntime::CaptureMemoryBudgetSnapshot()` 或一个传入的确定性 budget snapshot 用于 planning pressure 决策。
  把 snapshot 当作 advisory：它在帧早期捕获，可能已过期，且 DXGI 与 VMA budget 语义不同。权威的失败是
  physicalization 时真实的 RHI 分配失败，而非 snapshot。
- 若所需 transient byte 超出声明 budget 且无合法 alias packing 可容纳，compile/physicalization 失败并带诊断。
- 把 imported/history/backbuffer 资源置于 transient physical allocation 之外。

Acceptance：

- 单元测试覆盖：非重叠资源共享 alias group、重叠资源不共享、不兼容 format/usage 不共享、RHI-merge 拒绝的 group
  以具名原因拆分、超出 budget 以具名资源失败。
- 一个单元测试证明被 cull 的 pass 不改变存活资源的 alias grouping（post-cull interval 正确性）。

### Batch 3 - Persistent Transient Pool And Physicalization

添加跨帧持久化 transient pool 与一个 FrameGraph physicalization 步骤，通过该 pool 将 plan 绑定到真实 backing
block 和 placed 资源。

Tasks：

- 添加一个由 `ForwardRenderPipelineInstance` 持有的 `TransientResourcePool`（位于 `duct_render_pipeline_forward`，
  该层已持有 `RHIDevice*` 和 `GpuRuntime*`，并已链接 `duct_frame_graph` 与 `duct_gpu_runtime`）—— 见 "Resolved
  Ownership Decision"。它是一个大小为 `maxFramesInFlight`（当前为 2）的 per-slot ring。每个 slot 将一个 plan key
  （resource desc canonical form + alias group identity）映射到缓存的 `RhiBackingBlockHandle` + placed
  `TextureHandle`/`BufferHandle`。它不被 FrameGraph 或 `RenderFrameLifecycle` 持有，且不持有任何 asset identity。
- 添加一个显式 API，例如 `FrameGraph::PhysicalizeTransientResources(...)` 或一次 pre-execute 调用，接受
  `rhi::RHIDevice&`、`TransientResourcePool&`、backend-neutral 的 transient ledger sink、frame serial/progress context
  与 policy。不要把 allocation 隐藏到 `Compile()` 里，因为 `Compile()` 是仅 CPU 且可在无 device 下测试。
- Pool lookup 优先：对每个计划中的 backing block，如果缓存的 slot 匹配 plan key 且其先前 GPU progress 已 retire，则
  复用现有 backing block 与 placed resource 对象。仅在 miss / resize / topology 或 budget 变化时才调用 RHI 分配。
- miss 时，从组上的 `RHIDevice::MergePlacedRequirements`（Batch 0）确定 backing block 大小，然后
  `RHIDevice::AllocateBackingBlock`，然后每个成员执行 `CreatePlacedBuffer` / `CreatePlacedTexture`。
- 在产品/runtime 层提供一个 `GpuRuntime` adapter，实现 ledger sink 并调用 `GpuRuntime::TrackAllocation` /
  retirement API。将 `GpuRuntime` 具体类型保持在 FrameGraph public header 之外。
- 通过 `GpuRuntime::TrackAllocation` 跟踪每个 placed transient，使用 `GpuAllocationStrategy::BackingBlockPlaced`、
  `GpuAllocationUsage::TransientAliasable` 与正确的 `PlacedTransient*` resource kind。Pool 复用时为新帧重新跟踪同一
  underlying allocation，而不是把它当作新 allocation 二次计数。
- 失败时仅回滚本帧新创建的 placed 资源、backing block 与 GPU Runtime record；仅复用（本帧未创建）的 pool slot 原封不动
  归还到 pool，不要销毁。
- 把所得 handle 存入独立的 `FrameGraphPhysicalization` 对象（不写入不可变的 `FrameGraphCompilePlan`）。
  `Execute(device, cmdList, physicalization)` 把它作为显式参数接受；`ExecuteContext` 与 barrier 解析从其中读取 handle。
  这是敲定的保存位置，不是 “execution plan 或独立 plan” 的二选一。
- 添加 retirement 路径：在正常 submit 时，把 backing block 与 placed 资源归还到 pool slot，而非释放。该 pool slot 仅在
  `RenderFrameLifecycle::MarkGpuFenceRetired(slot)` 为该 slot 触发时才被标记为可复用（lifecycle 是 timing 权威；pool 通过
  既有 retirement-waiter callback 订阅，不给 `render_core` 添加 `gpu_runtime` 依赖）。Pool 仅在 resize/shutdown/eviction
  时释放 underlying RHI backing，且仅在该 slot 的 GPU progress 被 retire 之后。不要发明一套与 lifecycle slot ring 平行的第二套
  retirement 机制。

Acceptance：

- 物理化后 `ExecuteContext::ResolveTexture` 与 `ResolveBuffer` 为声明 transient 资源返回有效 handle。
- 执行一个 live transient texture/buffer pass 在 physicalization 成功后不再以 “requires a physical handle” 失败。
- 一个 steady-state 测试证明：在 graph 不变的情况下连续运行两帧，第二帧零次新 `AllocateBackingBlock` /
  `CreatePlaced*` 调用（pool 复用），且 resize 会强制重新分配。
- 在 physicalization 中途失败不留 RHI backing leak，也不留 GPU Runtime transient leak record，并且不损坏或泄漏本帧复用
  的 pool slot。

### Batch 4 - Aliasing Barrier And Initialization Enforcement

使 physical aliasing 在构造上安全。

Tasks：

- 对任何 `physicalAliasingEnabled=true` 的 placed 资源要求 `RhiPlacedResourceInitialization::FullOverwrite`、`Clear` 或
  `Discard`。
- 根据首次使用推导 initialization policy：
  - color/depth attachment 且 load op 为 clear 的可用 `Clear`；
  - 完整 buffer/texture write 仅当 plan 能证明完全覆盖时可用 `FullOverwrite`；
  - 对 depth-stencil 格式，覆盖/clear 证明必须同时覆盖 depth 与 stencil 两个 aspect；只证明了 depth aspect 的
    clear/overwrite 不合格该资源参与 aliasing；
  - 否则要求显式 `Discard` policy 或拒绝该资源的 aliasing。
- 对任何复用 backing range 的资源，在其首次使用之前发出真实 RHI aliasing barrier（Batch 0），此外还在
  compile/debug plan 中记录 alias hazard。Plan record 用于诊断；发出的 barrier 才是正确性机制。二者互不替代。
- 在 compile/debug plan 中添加 aliasing hazard record，使 backend 失败能指向别名 alias group 与资源 pair。
- 对 partial write、read-before-write、history 资源、imported 资源与 AS/scratch 拒绝 aliasing，直到 native AS ownership 与
  scratch 复用规则闭合。

Acceptance：

- 单元测试证明首次使用为读或 partial/unknown write 时 aliasing 被拒绝。
- 单元测试证明 clear/full-overwrite/discard initialization 是必需的且在 plan 中可见，包括 depth-stencil dual-aspect
  规则。
- 一个测试证明真实 aliasing barrier 在复用 backing range 首次使用之前被发出（而不只是记录）；GPU 侧的 clean 由 Batch 5 中
  一个 debug-layer-clean 运行来验证。
- RHI placed-resource 校验错误携带 FrameGraph 资源名传播。

### Batch 5 - Product Path Integration

把 transient allocation 接入真实 Forward 产品路径，不带 backend-specific 分支。

Tasks：

- 把 physicalize 调用接入 `engine/application/product_render_frame_driver.cpp::RenderOneFrame()`，位于
  `graph.Compile()` 与 `graph.Execute()` 之间（约 151-160），传入 `ForwardRenderPipelineInstance` 持有的
  `TransientResourcePool`、`RHIDevice&` 与 GpuRuntime ledger sink。
- 更新 Forward/postprocess 对 FrameGraph 的使用，凡是当前依赖 imported/backed 资源或因无 physical handle 而失败的
  live transient color/depth/intermediate buffer，都要改为走 transient 路径。
- 保持 Forward 与 postprocess 代码 backend-neutral；上层不得出现 `if backend == D3D12` 分支。
- 将 pool 归还钩入 `RenderFrameLifecycle` 的 per-slot retirement 信号（`RetireRenderFrame` / `MarkGpuFenceRetired` 路径，约
  204/240）：正常 submit 时 slot 的 transient 归还到 pool，并仅在该 slot fence 被 retire 后变为可复用；abort 时按
  never-submitted 回滚。Lifecycle 仍留在 `render_core`，不添加 `gpu_runtime` 依赖。
- 确保 debug dump/artifact 在失败时包含 transient allocation plan 与 budget 诊断。

Acceptance：

- 既有 Forward transparency 与 D3D12 FrameGraph barrier gate 仍然通过。
- 一个新的或扩展的 GPU 测试证明的是 ALIASING 正确性，不只是单个 physical handle：两个 lifetime 不重叠的 transient
  资源共享一个 backing block，第二个在第一个之后取得该 range，并在其首次使用之前发出真实 aliasing barrier。
  单个非 aliased placed 资源不满足该 gate，因为它从不触发 hazard。
- GPU gate 在 backend debug/validation layer 启用下运行（D3D12 debug layer / Vulkan validation）且必须 clean：缺失或
  乱序的 aliasing barrier 必须使测试失败。没有 validation layer 的 green 运行不计。
- Steady-state pool-reuse gate（Batch 3）运行在真实产品路径上：两帧相同，第二帧零次重新分配。

### Batch 6 - Diagnostics, Leak Reports, And Documentation Sync

在实现之后闭合 observability 与 active docs。

Tasks：

- 把 transient allocation 详情加入 `FrameGraphDebugDump`。
- 为 transient budget exceeded、aliasing 因 incompatibility 被禁用、RHI allocation 失败、placed-resource 校验失败与
  device-lost poison 添加 pressure 诊断。
- 确保 `GpuRuntime::CaptureLeakReport()` 报告 transient suballocation，且在 retirement 后消失。
- 确保 `RHIDevice::CaptureResourceLeakReport()` 独立报告 backing block leak。
- 仅在实现改动变为真实后更新架构文档：
  `docs/architecture/01-core/03a-rendering-rhi.md`、
  `docs/architecture/01-core/03g-gpu-memory.md`、
  `docs/architecture/01-core/03h-frame-resources-sync.md`，以及
  `docs/architecture/CODEBASE_REALITY.md`。
- 不要手编 generated archmap 输出。

Acceptance：

- Debug dump 能解释两个资源为何 alias / 为何不 alias。
- 成功 submit/retire 后与失败 physicalization rollback 后的 leak report 均为 clean。

## Concrete File Targets

主要实现目标：

- `engine/rendering/frame_graph/frame_graph_compile_plan.h`
- `engine/rendering/frame_graph/frame_graph_compile_plan.cpp`
- `engine/rendering/frame_graph/frame_graph.h`
- `engine/rendering/frame_graph/frame_graph.cpp`
- `engine/rendering/frame_graph/CMakeLists.txt`

预期辅助目标：

- `engine/rendering/render_transient_runtime/**`（新模块 `duct_render_transient_runtime`：
  `TransientResourcePool` 实现；链接 `duct_frame_graph duct_rhi duct_gpu_runtime`）
- `engine/rendering/pipelines/forward/**`（`ForwardRenderPipelineInstance` 持有 pool 并实现 neutral physicalization hook）
- `engine/application/product_render_frame_driver.cpp`（在 Compile 和 Execute 之间调用 neutral hook；不做 Forward cast）
- `engine/rendering/render_core/**`（`RenderPath`/physicalization-provider interface 增加 neutral
  `PhysicalizeFrameGraph`/`SubmitPhysicalizedFrame`/`AbortPhysicalizedFrame` 方法；render_core 不增加
  `duct_gpu_runtime` 链接）
- `engine/rendering/gpu_runtime/gpu_runtime.h`
- `engine/rendering/gpu_runtime/gpu_runtime.cpp`
- `engine/rendering/gpu_runtime/gpu_runtime_diagnostics.cpp`
- `engine/rendering/gpu_runtime/gpu_runtime_internal.h`
- `engine/rendering/rhi/rhi_device.h`（新增 `MergePlacedRequirements`；requirement query 已存在）
- `engine/rendering/rhi/rhi_resource_desc.h`（新增 `RhiMergedBackingRequirement`）
- `engine/rendering/rhi/rhi_rendering.h`（新增 `ResourceBarrierKind::Aliasing` + `ResourceAliasingBarrierDesc`）
- `engine/rendering/rhi/rhi_command_list.h`（在 `TransitionResources` 路径上提交 aliasing barrier）
- `engine/rendering/vulkan/**`（merge intersection；通过 vk command list 的 `VkImageMemoryBarrier2`/`VkBufferMemoryBarrier2`
  aliasing 语义；`vmaCreateAliasingImage2`/aliasing-buffer binding）
- `engine/rendering/d3d12/**`（family-key merge；`D3D12_RESOURCE_BARRIER_TYPE_ALIASING`）
- `engine/rendering/rhi/rhi_gpu_diagnostics.h`
- `tests/shared/rendering/mock_rhi_device.h`（可配置 per-resource mask、mock merge query、记录 aliasing barrier、
  backing/placed 失败注入）
- `tests/unit/rendering/test_frame_graph.cpp`
- `tests/unit/rendering/test_rhi_resource_desc.cpp`
- `tests/unit/rendering/test_rhi_backing.cpp`
- `tests/unit/rendering/test_gpu_runtime_targets.cpp`
- `tests/integration/rendering/test_d3d12_frame_graph_barriers.cpp`
- 仅在现有文件会变得过宽时，才在 `tests/unit/rendering/` 或 `tests/integration/rendering/` 下添加聚焦新测试
  （transient-pool 复用测试与 aliasing-barrier GPU 测试是可能新增的）。
- `tests/unit/rendering/CMakeLists.txt`
- `tests/integration/rendering/CMakeLists.txt`

代码变为真实后的架构/doc 目标：

- `docs/architecture/01-core/03a-rendering-rhi.md`
- `docs/architecture/01-core/03g-gpu-memory.md`
- `docs/architecture/01-core/03h-frame-resources-sync.md`
- `docs/architecture/CODEBASE_REALITY.md`

Out of scope：

- `docs/plans/batch-rf-12-render-asset-cook-pipeline-spec.md`
- `tools/asset_importer/**`
- `tools/asset_database/**`
- `tools/asset_manifest_io/**`
- 新的 `tools/cook/**` 或 `tools/pack/**`
- asset identity/resource schema 文件，除非后续 RF-12 任务显式索要。

## Error Handling / No Silent Fallback Contract

- 所有可失败的 public 或 cross-module 操作返回 `duct::Result<T>` / `Result<void>`。
- Allocation 失败必须给出 FrameGraph 资源名、请求 byte、alignment、domain、budget class 与 backend/RHI 诊断消息。
- Budget pressure 必须返回诊断或显式 policy 结果；不得静默降低分辨率、cull 掉必需的 pass、绑定 default 资源，或切换到
  committed fallback 资源。
- Alias 拒绝必须记录具体原因：lifetime 重叠、kind/format/usage/alignment 不兼容、memory-compatibility 交集为空
  （来自 `MergePlacedRequirements`）、缺少 initialization proof、imported/history 资源、queue hazard 或
  unsupported AS/scratch physicalization。
- Alias group 的 memory-compatibility 仅由 `RHIDevice::MergePlacedRequirements` 决定。FrameGraph 不得基于 per-resource
  `mask & mask != 0` 测试批准 group；Vulkan intersection trap 使之不健全。
- 复用 backing range 的首次使用之前必须发出真实 aliasing barrier。因为 “plan 已记录 hazard” 就省略它，是缺陷，不是允许的
  优化。
- Physicalization rollback 对新创建资源必须是 all-or-nothing。失败的分配不得让一个 partially physicalized graph 可执行，
  也不得销毁本帧仅复用（未创建）的 pool slot。
- Steady-state 帧必须复用 pooled transient backing/placed 对象。每帧为不变的 transient 资源重新分配是拒绝的非最终路径，
  不是可接受的简化。
- Transient allocation record 必须随已提交 GPU progress retire，且 pooled slot 在其先前 GPU progress 被 retire 之前不得
  交给新帧。`WaitIdle()` 仅允许用于 shutdown/test cleanup，不得用于常规的 per-frame 回收。
- 提交后的 device-lost 必须毒化受影响的 transient record、backing block 与 pool slot，直到可以证明安全清理。
- 缺少 RHI placed-resource 支持、缺少 `MergePlacedRequirements` 或缺少 aliasing-barrier 支持 是带诊断的设置/调用时错误，
  不是隐藏的 committed-resource fallback。
- FrameGraph/GPU Runtime 的 public contract 中不得出现 VMA、D3D12MA、`VkDeviceMemory`、`ID3D12Heap`、`VmaAllocation` 或
  `D3D12MA::Allocation` 类型。

## Tests / Verification

所需 CPU/unit 覆盖：

- `duct_test_frame_graph`
  - alias plan 将非重叠兼容的 transient texture/buffer 分到同一 group。
  - 重叠资源不 alias。
  - 不兼容 format/usage/domain/alignment 资源不 alias。
  - 被 RHI merge query 拒绝的 group（Vulkan 空交集 / D3D12 family key 不匹配）以具名原因拆分为独立 backing block。
  - lifetime interval 是 post-cull：被 cull 的 pass 不改变存活资源的 alias group。
  - 贪心线性扫描 packing 跨运行确定且稳定。
  - 超出 budget 的 transient plan 可见地失败。
  - transient physicalization 堊充 `ExecuteContext` 所用的 texture/buffer handle。
  - physicalization rollback 不留 RHI/GPU Runtime leak，并保留复用的 pool slot。
  - steady state：两帧相同复用 pooled backing/placed 对象，第二帧零次重新分配；resize 强制重新分配。
  - aliasing 要求 clear/full-overwrite/discard initialization，包括 depth-stencil dual-aspect。
  - 复用 range 首次使用之前发出真实 aliasing barrier（而不只是记录）。
  - 旧的 conservative no-reuse 行为仅作为显式 disabled policy 被测试。
- `duct_test_rhi_backing` / `duct_test_rhi_resource_desc`
  - placed buffer/texture 校验仍然以 `Uninitialized` 拒绝 aliasing。
  - placed resource 兼容规则覆盖 FrameGraph 需要的任何新字段。
  - `MergePlacedRequirements` 拒绝 Vulkan mask 空交集与不匹配的 D3D12 family key，并为兼容 group 返回正确的 merged
    size/alignment/compatibility。
- `duct_test_gpu_runtime`
  - transient suballocation record 包含 backing block/offset/debug name。
  - transient suballocation leak record 在 retired release 后清除。
  - Pool 复用重新跟踪同一 underlying allocation，而不是把新 allocation 二次计数。
  - 确定性 budget provider 驱动 transient planning pressure。

所需 GPU/integration 覆盖：

- `duct_test_d3d12_frame_graph_barriers`
  - 扩展或增加同级 target，证明两个共享同一 backing block 的 transient 资源，其第二个首次使用之前发出真实
    `D3D12_RESOURCE_BARRIER_TYPE_ALIASING`，并通过 FrameGraph 在 D3D12 上执行。D3D12 debug layer 必须启用且 clean；
    缺失或乱序的 aliasing barrier 必须使测试失败。
  - 单个非 aliased placed 资源不足以覆盖该 gate。
- 既有 Vulkan/default FrameGraph 或 Forward GPU gate
  - 如果当前没有 target 覆盖，则新增一个 transient placed texture aliasing 路径，启用 Vulkan validation 且 clean。
- 既有 Forward 产品测试
  - 保持 `duct_test_forward_transparency` 与 D3D12 Forward gate green；RF-11.2 不得回退 Forward 路径行为。

实现验证命令：

关于 `-R "^duct_test_frame_graph::"` 过滤形式的说明：本 repo 通过带 `TEST_PREFIX "${target}::"`
的 `gtest_discover_tests` 注册 gtest case（`cmake/DuctTests.cmake:70`），因此真实 CTest 名为
`duct_test_frame_graph::Suite.Case`。`::` 前缀过滤是正确且有意的；不要把它 “fix” 成 `^duct_test_frame_graph$` ——
那种锁定形式匹配不到任何已发现的 test，并在 `--no-tests=error` 下使运行失败。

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

GPU gate：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_d3d12_frame_graph_barriers::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_frame_graph_barriers::"
```

若实现更新架构文档或 CMake target 边界，运行以下架构/hygiene gate：

```powershell
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

仅起草本 RF-11.2 spec 的 doc-only 工作只需要创建文件后运行 `git diff --check`。

## Commit Slicing

推荐实现 commit（按 milestone 分组）：

RF-11.2A —— RHI 前置条件：
1. 由 RF-11.2 prep 完成：`feat(rhi): expose placed resource allocation requirements`（已 land）
2. `feat(rhi): add placed-requirement merge query`（Batch 0A）
3. `feat(rhi): add aliasing resource barrier`（Batch 0B）

RF-11.2B —— 逻辑 physicalization plan：
4. `feat(frame_graph): define transient physical allocation plan`（device-free logical plan）
5. `feat(frame_graph): add deterministic alias compatibility packing`（post-cull，RHI-merge-gated）

RF-11.2C —— pool + physicalization：
6. `feat(rendering): add reusable transient resource pool module`
7. `feat(frame_graph): physicalize transients through rhi placed resources`
8. `feat(frame_graph): enforce alias initialization, barriers, and rollback`
9. `feat(rendering): track frame graph transient allocations in gpu runtime`

RF-11.2D —— 产品接入 + gate：
10. `feat(rendering): add neutral frame-graph physicalization hook on render path`
11. `test(rendering): cover frame graph transient aliasing, pool reuse, and leaks`
12. `test(rendering): add gpu transient aliasing barrier gates`
13. `docs(rendering): sync frame graph transient allocation architecture`

顺序规则：0A + 0B（merge query + aliasing barrier）必须先于任何启用 physical aliasing 的 commit land；它们闭合
Vulkan intersection trap 与缺失 barrier 缺陷。不要 merge 一个启用 aliasing 的中间 commit 却没有：RHI merge query
控制兼容性、真实发出的 aliasing barrier、initialization proof、保留复用 pool slot 的无 leak rollback，以及显式诊断。
Neutral hook（10）必须与首个产品接线一起 land —— 而不是在其之后 —— 这样 Application 层才不会临时 cast 到 Forward 类型。

## Resolved Ownership Decision (verified against the real frame path)

这是一个曾经开放的问题；现在已从代码拍板，不再延后。真实产品 frame 路径是
`engine/application/product_render_frame_driver.cpp::RenderOneFrame()`，驱动
`AppSceneRenderPathAdapter` -> `RenderRuntimeInstance` -> `ForwardRenderPipelineInstance`。迫使该决策的验证事实：

- `FrameGraph` 是 `RenderOneFrame()`（约第 125 行）中的 per-frame STACK local。它 poolless 且每帧销毁。它不得持有
  持久化 memory。已确认。
- `RenderFrameLifecycle`（`engine/rendering/render_core/render_frame_lifecycle.h`）持有 frame-in-flight ring
  （`slotSerials_`、`slotInUse_`、`activeSlot_`）与 retirement 信号（`MarkGpuFenceRetired`）。但它位于
  `duct_render_core`，链接 `duct_core duct_rhi duct_frame_graph` 而非 `duct_gpu_runtime`，且不直接碰任何 `RHIDevice`、
  fence 或 `GpuProgress`。它是一个 device-abstracted slot orchestrator。
- `GpuRuntime` 由 application 持有，并以 `ForwardRenderPipelineInstance` 上的 `ForwardSceneRuntimeContext` 中的
  `GpuRuntime*` 形式到达 render 路径。只有 `duct_render_pipeline_forward` 链接 `duct_gpu_runtime`（PRIVATE）；
  `render_runtime` 不链接。
- Frames in flight = 2（`kAppSceneFramesInFlight`）；slot index = `(serial - 1) % maxFramesInFlight`。D3D12 已为
  per-slot command allocator，所以 per-slot ring 是既有形状。

决策：不要把 pool 放在 `RenderFrameLifecycle`（那会把 device allocation 和一个 `gpu_runtime` 链接拖进一个有意保持
  device-abstracted 的 orchestrator —— 反向依赖违规）。拆分职责：

- **Pool 实现**位于一个小型可复用模块 `engine/rendering/render_transient_runtime/`（新 target
  `duct_render_transient_runtime`，链接 `duct_frame_graph duct_rhi duct_gpu_runtime`）。`ForwardRenderPipelineInstance`
  （位于 `duct_render_pipeline_forward`，其已持有 `RHIDevice*` + `GpuRuntime*` 且已链接两个库）持有它一个实例 —— 它
  不把 pool 代码 inline 到 `traditional_geometry_backend.cpp`。把实现放在独立模块，使 allocation + tracking 留在它们已
  合法的位置，不给 `render_core` 新增跨库依赖，并让未来 Deferred/shadow/capture pipeline 复用同一个 pool 而不是复制
  Forward 的。
- `RenderFrameLifecycle` 仍是 **timing authority only**：持有 slot ring 并发出 begin-slot 与 `MarkGpuFenceRetired(slot)`
  信号。Pool 订阅这些信号（通过既有 retirement-waiter/callback seam，而非通过添加 `gpu_runtime` 依赖到 render_core）。
  Lifecycle 说话 slot 何时可复用；Pool 决定复用什么。
- Application frame driver 不得知道 Forward 具体类型。它调用 render-path/lifecycle interface 上的 neutral
  physicalization hook（`PhysicalizeFrameGraph` / `SubmitPhysicalizedFrame` / `AbortPhysicalizedFrame`）；Forward 路径
  实现它并在背后持有 pool。`product_render_frame_driver.cpp` 中法无 `dynamic_cast` 到 `ForwardRenderPipelineInstance`。
- Pool 是一个大小为 `maxFramesInFlight` 的 per-slot ring。复用 key =
  `(resource desc canonical form + alias-group identity + frame-in-flight slot)`。一个 slot 的 transient 仅在该 slot 的
  `MarkGpuFenceRetired` 触发后才能再被发出，这在不发明第二套 retirement 机制的前提下满足了 "无在用复用" invariant。
- Physicalization 拆分，使 `Compile()` 保持纯 CPU：`BuildPhysicalizationPlan(device, budget)` 读取 device requirement +
  merge query（不创建 GPU 资源），`Physicalize(plan, pool, device, sink)` 创建/复用资源，
  `Execute(device, cmdList, physicalization)` 显式接收结果。Neutral hook 在 `RenderOneFrame()` 中的
  `graph.Compile()` 与 `graph.Execute()` 之间驱动这些。Pool 归还发生在该 slot 的 lifecycle retirement 信号上。这与既有
  Compile -> (new physicalize) -> Execute -> Submit -> Present -> Retire 顺序一致。

对 batch 的后果：Batch 3 的 `TransientResourcePool` 是一个新 `duct_render_transient_runtime` target，由
`ForwardRenderPipelineInstance` 持有，不是 `render_core`/lifecycle 成员，也不 inline 到 Forward backend cpp。Batch 5 把
neutral physicalization hook 加到 render-path interface 并接入 `product_render_frame_driver.cpp`（无 Forward cast），
pool 归还发生在 lifecycle retirement callback 上。`duct_render_transient_runtime` 是唯一被允许链接 `duct_gpu_runtime`
的新库。

## Stop Conditions / Open Questions

立即停止的场合：

- FrameGraph transient allocation 需要 include Vulkan/D3D12 backend-private header。
- RHI placed resource requirement query 无法从真实 Vulkan/D3D12 backend API 或 allocator metadata 实现。先停下并解决
  该 RHI 前置条件；不要猜 size 或使用 magic constant。
- `RHIDevice::MergePlacedRequirements` 无法在两个 backend 上健全地判定 shared-backing 兼容性
  （Vulkan mask intersection、D3D12 family-key match）。不要回退到 FrameGraph 中 per-resource `mask & mask != 0`
  测试 —— 那是已知不健全的 Vulkan trap。
- RHI 无法在目标 backend 上发出真实 aliasing barrier。在 barrier 出现之前，physical aliasing 必须保持禁用
  （显式保守 policy）；没有 barrier 不得 alias。
- Physical aliasing 无法证明首次使用是 full overwrite、clear 或 discard（depth-stencil 需两个 aspect 都证明）。
- 持久化 transient pool 无法保证 slot 仅在其先前 GPU progress 被 retire 后才被复用。不得发出在用 backing range。
- 实现需要在 backing block 分配失败后使用 committed resource 作为隐藏 fallback，或者每帧重新分配 transient 资源
  而不是走 pooling。
- Transient retirement 无法绑定到一个已提交的 `GpuRetirementToken`。
- 提交后 device-lost 状态无法阻止不安全的 backing/pool-slot 复用。
- Queue aliasing/reuse 需要尚未实现的 async queue wait/signal。
- AS/scratch physicalization 需要仍缺失的 native AS ownership；保持 AS/scratch 为带显式诊断的 unsupported，
  或拆出一个前置 AS batch。
- 某个要求行为会改动 public render asset/cook/pack identity 语义；把那件事推迟到 RF-12 并停止 RF-11.2。

编码前需从 repo 证据回答的开放问题：

- 第一个 production transient 资源集是什么：Forward scene color/depth、tonemap intermediate，还是一个专门的
  test-only graph？默认计划：先从一个聚焦 test graph 开始，再接入当前走 FrameGraph 的最小 Forward transient。
- Pool 是按固定 budget evict 还是仅在 resize/topology 变化时 evict？默认计划：先仅在 resize/topology/budget-pressure
  变化时 evict；后续在同一 pool API 后增加 LRU eviction。

（已解决并移至 "Resolved Ownership Decision"：pool 位置，以及 physicalization 是否是显式调用。没有新 repo 证据不得
重新开放它们。）
