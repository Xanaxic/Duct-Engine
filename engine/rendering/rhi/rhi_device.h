#pragma once

#include "rhi_adapter.h"
#include "rhi_bind_group.h"
#include "rhi_command_list.h"
#include "rhi_config.h"
#include "rhi_copy.h"
#include "rhi_device_lost.h"
#include "rhi_gpu_diagnostics.h"
#include "rhi_pipeline.h"
#include "rhi_pipeline_cache.h"
#include "rhi_presentation.h"
#include "rhi_resource_desc.h"
#include "rhi_shader.h"
#include "rhi_timestamp.h"
#include "rhi_types.h"

#include "engine/core/error/result.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <variant>

namespace duct::platform {
class Window;
} // namespace duct::platform

namespace duct::rhi {

inline constexpr std::uint32_t kApiVersion = 13;

// Backend-neutral device limits used by upload, readback, descriptor, and placed-resource
// contracts. Backends must fill these from the real device/API limits instead of hardcoding
// upload/readback alignment policy in higher layers.
struct DeviceLimits {
    std::uint32_t maxTexture2DDimension = 0;
    std::uint32_t maxTexture2DArrayLayers = 0;
    std::uint32_t maxTexture3DDimension = 0;
    std::uint64_t maxStorageBufferRange = 0; // Bytes in a single storage-buffer binding.
    std::uint64_t nonCoherentAtomSize = 1;
    std::uint64_t dynamicUniformBufferOffsetAlignment = 1;
    std::uint64_t dynamicStorageBufferOffsetAlignment = 1;
    std::uint64_t bufferCopyOffsetAlignment = 4;
    std::uint64_t bufferCopyRowPitchAlignment = 1;
    // Frame command texture uploads also require alignment to the format's texel block size.
    std::uint64_t textureUploadOffsetAlignment = 1;
    std::uint64_t textureUploadRowPitchAlignment = 1;
    std::uint64_t placedBufferAlignment = 1;
    std::uint64_t placedTextureAlignment = 1;
    std::uint64_t backingBlockAlignment = 1;
    std::uint64_t minAccelerationStructureScratchOffsetAlignment = 1;
    std::uint64_t maxAccelerationStructurePrimitiveCount = 0;
    std::uint64_t maxAccelerationStructureGeometryCount = 0;
    std::uint64_t maxAccelerationStructureInstanceCount = 0;
    double timestampPeriodNs = 0.0;
    float maxSamplerAnisotropy = 1.0F;
    float maxSamplerLodBias = 0.0F;
    std::uint32_t maxFragmentSamplers = 0;
    std::uint32_t maxFragmentSampledImages = 0;
    std::uint32_t timestampValidBits = 0;
    bool timestampQueries = false;
    std::uint32_t indexedTableVersions = 0;
    std::uint32_t maxIndexedFragmentSampledTextures = 0;
    std::uint32_t maxIndexedFragmentSamplers = 0;
    std::uint32_t maxIndexedFragmentReadOnlyBuffers = 0;
};

[[nodiscard]] inline auto ValidateTexture3DExtent(const TextureDesc& desc, std::uint32_t limit)
    -> Result<void> {
    if (desc.width > limit || desc.height > limit || desc.depth > limit) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Texture3D extent exceeds the device dimension limit",
                                 ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

struct IndexedTableLimit {
    // Only set when admission fails. Names identify the failed limit, not a backend object.
    const char* requirement = nullptr;
    std::uint64_t required = 0;
    std::uint64_t available = 0;
};

// Backend-neutral capability contract for features exposed through the public RHI API.
// Values describe what this Device implementation can actually execute, not every physical
// API/GPU capability discovered during backend probing.
struct FeatureProfile {
    Backend backend = Backend::Vulkan;
    std::uint32_t maxPushConstantBytes = 0;
    std::uint32_t maxBindGroups = 0;
    bool supportsSeparateTextureSampler = false;
    bool supportsCombinedImageSampler = true;
    bool supportsDedicatedCopyQueue = false;
    bool supportsBindless = false;
    bool supportsDeviceLocalHostVisibleMemory = false;
    bool supportsBufferDeviceAddress = false;
    bool supportsAccelerationStructures = false;
    bool supportsInlineRayQuery = false;
    bool supportsSparseTiledResources = false;
    bool supportsTextureCompression = false;
    bool supportsDefragRelocation = false;
    bool supportsMemoryBudget = false;
    bool supportsWireframeFill = false;
    DeviceLimits limits{};
    bool supportsIndexedMaterialTable = false;
    IndexedTableLimit indexedTableFailure{};
};

[[nodiscard]] inline auto ValidateGraphicsPipelineSupport(const GraphicsPipelineDesc& desc,
                                                          const FeatureProfile& profile)
    -> Result<void> {
    if (desc.fillMode == FillMode::Wireframe && !profile.supportsWireframeFill) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "GraphicsPipelineDesc: Wireframe requires fillModeNonSolid / wireframe fill capability",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

struct TextureFormatSupport {
    bool sampled = false;
    bool linearFilter = false;
    bool cube = false;
    bool storageWrite = false;
    bool storageReadWrite = false;
};

[[nodiscard]] inline auto ValidateTextureFormatSupport(const TextureDesc& desc,
                                                       TextureFormatSupport support,
                                                       bool linearFilter = false) -> Result<void> {
    const char* missing = nullptr;
    if (HasAnyFlag(desc.usage, TextureUsage::Sampled) && !support.sampled)
        missing = "sampled";
    else if (HasAnyFlag(desc.usage, TextureUsage::Storage) && !support.storageWrite)
        missing = "storage write";
    else if (linearFilter && !support.linearFilter)
        missing = "linear filter";
    else if (desc.dimension == TextureDimension::TextureCube && !support.cube)
        missing = "cube";
    if (missing != nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string("Unsupported texture format ") +
                                     FormatName(desc.format) + " for " + missing + " asset '" +
                                     (desc.debugName ? desc.debugName : "unnamed texture") + "'",
                                 ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

// Device is owned by the render thread unless a backend explicitly documents stronger
// guarantees. Frame lifecycle, command-list creation, resource creation/destruction, and transition
// ownership must all be driven from that owner thread. Higher layers may move ownership by
// serializing calls through their own scheduler, but the public RHI contract remains single-owner
// until an async queue backend defines its synchronization surface.
class Device {
  public:
    virtual ~Device() = default;

    [[nodiscard]] virtual Backend GetBackend() const noexcept = 0;
    [[nodiscard]] virtual auto GetFeatureProfile() const noexcept -> const FeatureProfile& = 0;
    [[nodiscard]] virtual auto QueryPipelineCacheIdentity() const -> Result<PipelineCacheIdentity> {
        return Result<PipelineCacheIdentity>::Ok(
            {.backend = GetBackend(), .unavailableReason = "Backend has no native pipeline cache"});
    }
    // Owner thread only; once, before the first attempted PSO creation.
    [[nodiscard]] virtual auto InitializePipelineCache(PipelineCacheSeed)
        -> Result<PipelineCacheInitReport> {
        return Result<PipelineCacheInitReport>::Ok({});
    }
    // The caller must have stopped PSO creation, destroyed all PSOs and drained the device.
    [[nodiscard]] virtual auto ExportPipelineCacheData() -> Result<PipelineCacheExport> {
        return Result<PipelineCacheExport>::Ok({});
    }
    [[nodiscard]] virtual auto GetPipelineCacheStats() const noexcept -> PipelineCacheStats {
        return {};
    }
    [[nodiscard]] virtual auto GetValidationDiagnostics() const noexcept
        -> ValidationDiagnosticsHandle = 0;
    // Backend-owned terminal state: confirmed native loss, or software tracking failure after
    // draining submitted GPU work. Either permits retirement owners to abandon this generation
    // without another wait. Publication and observer notification both require that guarantee.
    // FrameLifecycleState::DeviceLost alone only ends CPU tracking and provides no such proof.
    [[nodiscard]] virtual bool IsDeviceLost() const noexcept = 0;
    [[nodiscard]] virtual auto RegisterDeviceLostObserver(DeviceLostObserverCallback callback)
        -> Result<DeviceLostObserverId> = 0;
    virtual void UnregisterDeviceLostObserver(DeviceLostObserverId id) noexcept = 0;

    // Device capability queries.
    // Returns the negotiated depth attachment format for this device, ordered by
    // kPreferredDepthFormats. Format::Undefined means no preferred depth format was reported;
    // depth-capable callers must fail explicitly.
    [[nodiscard]] virtual auto GetPreferredDepthFormat() const noexcept -> Format = 0;

    // Whether the given format is usable as a depth attachment on this device.
    // Non-depth formats always return false.
    [[nodiscard]] virtual auto IsDepthFormatSupported(Format format) const noexcept -> bool = 0;

    [[nodiscard]] virtual auto QueryTextureFormatSupport(Format format) const noexcept
        -> TextureFormatSupport = 0;

    [[nodiscard]] virtual auto CreatePresentationTarget(const platform::Window& window,
                                                        const PresentationTargetDesc& desc)
        -> Result<PresentationTargetHandle> = 0;
    [[nodiscard]] virtual auto GetPresentationTargetInfo(PresentationTargetHandle target) const
        -> Result<PresentationTargetInfo> = 0;
    [[nodiscard]] virtual auto
    NotifyPresentationTargetExtentChanged(PresentationTargetHandle target, std::uint32_t width,
                                          std::uint32_t height) -> Result<void> = 0;
    [[nodiscard]] virtual auto
    BeginPresentationBatch(std::span<const PresentationTargetRequest> requests)
        -> Result<BeginPresentationBatchOutcome> = 0;
    [[nodiscard]] virtual auto AbortPresentationBatch(PresentationBatch&& batch)
        -> Result<void> = 0;

    // Wait for all GPU work to complete. After device loss this must return in finite time;
    // callers that already observed Device::IsDeviceLost() should skip it.
    virtual void WaitIdle() noexcept = 0;

    // Wait for the submitted GPU work associated with a previous frame-resource context.
    //
    // This is the public RHI completion boundary used by higher-level frame lifecycle owners.
    // SubmitAndPresent() makes a frame visible to the GPU; this call is the corresponding
    // backend-neutral proof that the frame slot's submitted work has completed and per-frame
    // resources for that context may be retired/reused. If the frame was already retired by an
    // earlier wait or slot reuse, this returns Ok. Current backends accept only contexts produced
    // by their present-capable frame ring; headless/no-swapchain frame completion is not part of
    // this contract yet.
    [[nodiscard]] virtual auto WaitForFrameCompletion(FrameResourceContext context)
        -> Result<void> = 0;

    // These scalar accessors refer to the Graphics channel only.
    [[nodiscard]] virtual auto GetLastSubmittedGpuProgress() const noexcept -> GpuProgressValue = 0;
    [[nodiscard]] virtual auto GetCompletedGpuProgress() const noexcept -> GpuProgressValue = 0;
    [[nodiscard]] virtual auto IsGpuProgressRetired(GpuProgressValue value) const noexcept
        -> bool = 0;
    [[nodiscard]] auto QueueDeviceGeneration() const noexcept -> std::uint64_t {
        return queueDeviceGeneration_;
    }
    [[nodiscard]] virtual auto GetQueueTopology() const noexcept -> QueueTopology {
        QueueTopology topology;
        topology.channels[0] = {.graphics = true, .compute = true, .copy = true};
        return topology;
    }
    [[nodiscard]] virtual auto GetLastSubmittedFrontier() const noexcept -> GpuFrontier {
        return FrontierAt({GpuQueueClass::Graphics, GetLastSubmittedGpuProgress().value,
                           QueueDeviceGeneration()});
    }
    // Pin frame-slot allocations until an independently submitted batch retires, even if
    // the presentation list for the same frame never executes.
    virtual void RetainFrameBatch(std::uint32_t, QueuePoint) noexcept {}
    [[nodiscard]] virtual auto GetCompletedFrontier() const noexcept -> GpuFrontier {
        return FrontierAt(
            {GpuQueueClass::Graphics, GetCompletedGpuProgress().value, QueueDeviceGeneration()});
    }
    [[nodiscard]] virtual auto PollCompletedFrontier() -> Result<GpuFrontier> {
        if (IsDeviceLost())
            return Result<GpuFrontier>::Err(ErrorCode::DeviceLost, "Cannot poll a lost GPU device",
                                            ErrorSubsystem::Rendering);
        return Result<GpuFrontier>::Ok(GetCompletedFrontier());
    }
    [[nodiscard]] auto IsFrontierRetired(GpuFrontier frontier) const noexcept -> bool {
        return !IsDeviceLost() && Completed(GetCompletedFrontier(), frontier);
    }
    [[nodiscard]] auto GraphicsRetirementToken(GpuProgressValue receipt,
                                               std::uint64_t frameSerial = 0) const noexcept
        -> GpuRetirementToken {
        return {FrontierAt({GpuQueueClass::Graphics, receipt.value, QueueDeviceGeneration()}),
                frameSerial};
    }
    [[nodiscard]] auto LastSubmittedRetirementToken() const noexcept -> GpuRetirementToken {
        return {GetLastSubmittedFrontier()};
    }
    // Issue a completed retirement token only when the caller has explicit proof that all relevant
    // GPU work is already complete: device idle, a synchronous path that already waited, or a test
    // fake. Backends must reject this while a frame is in progress, because the current command
    // recording may already reference runtime-owned resources before submit/fence progress exists.
    // This is not a substitute for real last-use frame/submit progress.
    [[nodiscard]] virtual auto IssueCompletedRetirementToken(GpuQueueClass queue,
                                                             const char* debugName)
        -> Result<GpuRetirementToken> = 0;
    [[nodiscard]] virtual auto CaptureResourceLeakReport() const -> ResourceLeakReport {
        return {};
    }
    [[nodiscard]] virtual auto CaptureDescriptorHeapDiagnostics() const
        -> DescriptorHeapDiagnostics = 0;

    // Capture a backend-neutral GPU memory budget sample for the device's current state.
    // The returned snapshot is finalized: totals and per-heap/overall pressure use
    // FinalizeBudgetSnapshot/EvaluateGpuMemoryPressure semantics. The FeatureProfile
    // supportsMemoryBudget flag declares whether this device can produce real heap data. A
    // backend that cannot sample a real budget (missing capability/extension or an uninitialized
    // device) returns no heaps plus an explicit GpuPressureDiagnosticKind::UnsupportedFeature
    // diagnostic and keeps pressure Normal; it must not fabricate zero budget data.
    [[nodiscard]] virtual auto CaptureMemoryBudget() const -> GpuMemoryBudgetSnapshot = 0;

    // Query the current frame-resource context.
    // Valid ONLY while an active presentation batch owns the device frame.
    [[nodiscard]] virtual auto GetFrameResourceContext() const -> Result<FrameResourceContext> = 0;

    // Create a command list for the current frame.
    // The command list borrows the current frame's command buffer.
    // Only valid for the current frame — must not be stored across frames.
    [[nodiscard]] virtual auto BeginCommandList() -> Result<CommandList*> = 0;

    // The caller records and closes these lists. They belong to the resolved channel, never
    // carry presentation attachments, and must be submitted once or explicitly discarded.
    [[nodiscard]] virtual auto AcquireQueueCommandList(GpuQueueClass) -> Result<CommandList*> {
        return Result<CommandList*>::Err(ErrorCode::InvalidState,
                                         "Device does not provide independent queue recordings",
                                         ErrorSubsystem::Rendering);
    }
    [[nodiscard]] virtual auto DiscardQueueCommandList(CommandList&) -> Result<void> {
        return Result<void>::Err(ErrorCode::InvalidState, "List is not a queue recording",
                                 ErrorSubsystem::Rendering);
    }
    // Lists execute in span order. Declared entry states are checked against prior lists'
    // final states, or the committed state if no prior list established one. A failed
    // preflight or native submit does not publish resource state changes.
    [[nodiscard]] virtual auto SubmitQueueBatch(GpuQueueClass, std::span<CommandList* const>,
                                                std::span<const QueuePoint>)
        -> Result<SubmitQueueBatchOutcome> {
        return Result<SubmitQueueBatchOutcome>::Err(
            ErrorCode::InvalidState, "Device does not provide independent queue submissions",
            ErrorSubsystem::Rendering);
    }

    // ── Resource creation / destruction (RHI public API) ─────────────

    // Queue is an actual lane, not a queue preference that can fold to Graphics.
    [[nodiscard]] virtual auto GetTimestampCapabilities(GpuQueueClass queue) const noexcept
        -> TimestampCapabilities {
        if (queue != GpuQueueClass::Graphics)
            return {};
        const auto& limits = GetFeatureProfile().limits;
        return {limits.timestampQueries, limits.timestampValidBits, limits.timestampPeriodNs,
                false};
    }
    // InvalidData denotes unavailable native calibration, rather than device loss.
    [[nodiscard]] virtual auto ReadTimestampClock(GpuQueueClass queue = GpuQueueClass::Graphics)
        -> Result<TimestampClock> = 0;

    [[nodiscard]] virtual auto CreateTimestampQueryPool(const TimestampQueryPoolDesc& desc)
        -> Result<TimestampQueryPoolHandle> = 0;
    // The owner must retire all recorded uses before destroying the pool.
    virtual void DestroyTimestampQueryPool(TimestampQueryPoolHandle pool) noexcept = 0;
    // Non-blocking on the pool's actual queue. Ok(false) leaves out unchanged if the query
    // has not been resolved by a tracked submission or its queue point is still in flight.
    [[nodiscard]] virtual auto ReadTimestamps(TimestampQueryPoolHandle pool, std::uint32_t first,
                                              std::uint32_t count, std::span<std::uint64_t> out)
        -> Result<bool> = 0;

    [[nodiscard]] virtual auto CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle> = 0;
    virtual void DestroyBuffer(BufferHandle handle) noexcept = 0;
    [[nodiscard]] virtual auto IsBufferReleased(BufferHandle handle) const noexcept -> bool = 0;

    [[nodiscard]] virtual auto GetPlacedBufferRequirements(const BufferDesc& desc,
                                                           GpuMemoryDomain domain) const
        -> Result<PlacedResourceRequirements> = 0;
    [[nodiscard]] virtual auto GetPlacedTextureRequirements(const TextureDesc& desc,
                                                            GpuMemoryDomain domain) const
        -> Result<PlacedResourceRequirements> = 0;
    // Merge a group of placed-resource requirements and answer whether they can share one backing
    // block. Backend-specific memoryCompatibilityMask semantics stay inside the RHI: Vulkan
    // intersects hardware memoryTypeBits (AND; empty intersection rejects the group), D3D12
    // requires the synthetic domain/family key to match exactly. FrameGraph must consume only the
    // merged result and never interpret mask bits. Per-resource `mask & mask != 0` is insufficient
    // (Vulkan intersection trap) and must not be used as the aliasing safety gate.
    [[nodiscard]] virtual auto
    MergePlacedRequirements(std::span<const PlacedResourceRequirements> requirements) const
        -> Result<MergedBackingRequirement> = 0;
    [[nodiscard]] virtual auto AllocateBackingBlock(const BackingBlockDesc& desc)
        -> Result<BackingBlockHandle> = 0;
    virtual void ReleaseBackingBlock(BackingBlockHandle handle) noexcept = 0;
    // Owner-thread query for a backing from this device. Destroying placed resources and
    // requesting release may be deferred by the backend. No GPU query or wait.
    [[nodiscard]] virtual auto IsBackingBlockReleased(BackingBlockHandle handle) const noexcept
        -> bool = 0;
    [[nodiscard]] virtual auto CreatePlacedBuffer(const PlacedBufferDesc& desc)
        -> Result<BufferHandle> = 0;
    [[nodiscard]] virtual auto CreatePlacedTexture(const PlacedTextureDesc& desc)
        -> Result<TextureHandle> = 0;

    // Query buffer info (size, usage, memory type).
    [[nodiscard]] virtual auto GetBufferInfo(BufferHandle handle) const -> Result<BufferInfo> = 0;

    // Write data directly to CPU-visible buffer memory. This performs no GPU submission or wait,
    // so it may run during an active presentation batch. The caller owns range synchronization;
    // per-frame writers must use a retired frame-slot resource before overwriting its bytes.
    // GPU-only buffer writes return an error.
    [[nodiscard]] virtual auto WriteBuffer(BufferHandle handle, std::uint64_t offset,
                                           std::span<const std::byte> data) -> Result<void> = 0;

    // Copy buffer contents. src must have TransferSrc, dst must have TransferDst.
    // Blocking setup/tooling/offline helper: submits copy work and waits internally. Product frame
    // work must be recorded through the command list / FrameGraph path instead.
    [[nodiscard]] virtual auto CopyBuffer(BufferHandle src, BufferHandle dst,
                                          std::uint64_t srcOffset, std::uint64_t dstOffset,
                                          std::uint64_t size) -> Result<void> = 0;

    // Copy buffer contents to a texture subresource.
    // src must have TransferSrc, dst must have TransferDst.
    // Blocking setup/tooling/offline helper: submits copy work and waits internally. Row padding is
    // described by BufferTextureCopyRegion::bufferRowLength (texels) and must satisfy device
    // limits. Depth requires the entire selected 2D subresource; D16 and D32 retain their native
    // encoding. On success, a destination with Sampled usage is in ShaderRead on every backend.
    [[nodiscard]] virtual auto CopyBufferToTexture(BufferHandle src, TextureHandle dst,
                                                   const BufferTextureCopyRegion& region)
        -> Result<void> = 0;

    // Execute a validated group of blocking setup/tooling copies with one native queue
    // submission and one completion wait. Backends preflight every command before recording, so
    // validation failure leaves every destination unchanged. An empty batch is a successful no-op
    // and performs no native submission.
    // Successful texture destinations with Sampled usage finish in ShaderRead.
    [[nodiscard]] virtual auto
    ExecuteBlockingCopyBatch(std::span<const BlockingCopyCommand> commands)
        -> Result<BlockingCopyBatchCompletion> = 0;

    // Read bytes back from a CPU-visible buffer into a caller-owned span.
    // The buffer must be MemoryUsage::GpuToCpu; GPU-only buffer read returns an error.
    // Blocking setup/tooling/offline helper. NOT for per-frame readback; product frame work must
    // use the command list / FrameGraph path and async readback ownership when that path lands.
    [[nodiscard]] virtual auto ReadBuffer(BufferHandle handle, std::uint64_t offset,
                                          std::span<std::byte> dst) -> Result<void> = 0;

    // Never submits or waits. The token must prove completion of this buffer's writer; range
    // ownership remains with the caller (normally a GPU Runtime readback lease). May run while
    // another frame is active. The blocking setup ReadBuffer contract above is unchanged.
    [[nodiscard]] virtual auto ReadCompletedBuffer(BufferHandle, std::uint64_t,
                                                   std::span<std::byte>, const GpuRetirementToken&)
        -> Result<void> {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Device does not support completed buffer reads",
                                 ErrorSubsystem::Rendering);
    }

    // Copy a texture subresource region into a buffer (texture -> buffer).
    // src must have TextureUsage::TransferSrc, dst must have BufferUsage::TransferDst.
    // Reuses BufferTextureCopyRegion to describe the buffer layout + texture subresource/region.
    // Blocking setup/tooling/offline helper. Row padding is described by
    // BufferTextureCopyRegion::bufferRowLength and must satisfy device limits.
    [[nodiscard]] virtual auto CopyTextureToBuffer(TextureHandle src, BufferHandle dst,
                                                   const BufferTextureCopyRegion& region)
        -> Result<void> = 0;

    [[nodiscard]] virtual auto CreateShaderModule(const ShaderModuleDesc& desc)
        -> Result<ShaderHandle> = 0;
    virtual void DestroyShaderModule(ShaderHandle handle) noexcept = 0;

    [[nodiscard]] virtual auto CreatePipelineLayout(const PipelineLayoutDesc& desc)
        -> Result<PipelineHandle> = 0;
    virtual void DestroyPipelineLayout(PipelineHandle handle) noexcept = 0;

    [[nodiscard]] virtual auto CreateGraphicsPipeline(const GraphicsPipelineDesc& desc)
        -> Result<PipelineHandle> = 0;
    virtual void DestroyGraphicsPipeline(PipelineHandle handle) noexcept = 0;

    [[nodiscard]] virtual auto CreateComputePipeline(const ComputePipelineDesc&)
        -> Result<PipelineHandle> {
        return Result<PipelineHandle>::Err(ErrorCode::InvalidState,
                                           "Device does not support compute pipelines",
                                           ErrorSubsystem::Rendering);
    }
    virtual void DestroyComputePipeline(PipelineHandle) noexcept {}

    // ── Texture ─────────────────────────────────────────────────────
    [[nodiscard]] virtual auto CreateTexture(const TextureDesc& desc) -> Result<TextureHandle> = 0;
    virtual void DestroyTexture(TextureHandle handle) noexcept = 0;
    // Owner-thread poll of native destruction, not just logical handle invalidation.
    [[nodiscard]] virtual auto IsTextureReleased(TextureHandle handle) const noexcept -> bool = 0;
    [[nodiscard]] virtual auto GetTextureInfo(TextureHandle handle) const
        -> Result<TextureInfo> = 0;

    // ── Acceleration structures ─────────────────────────────────
    [[nodiscard]] virtual auto
    QueryAccelerationStructureBuildSizes(const AccelerationStructureBuildInputs&) const
        -> Result<AccelerationStructureBuildSizes> {
        return Result<AccelerationStructureBuildSizes>::Err(
            ErrorCode::InvalidData, "Device does not support acceleration structure builds",
            ErrorSubsystem::Rendering);
    }

    [[nodiscard]] virtual auto
    WriteAccelerationStructureInstances(BufferHandle, std::uint64_t,
                                        std::span<const AccelerationStructureInstance>)
        -> Result<void> {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Device does not support acceleration structure instances",
                                 ErrorSubsystem::Rendering);
    }

    [[nodiscard]] virtual auto CreateAccelerationStructure(const AccelerationStructureDesc& desc)
        -> Result<AccelerationStructureHandle> = 0;
    virtual void DestroyAccelerationStructure(AccelerationStructureHandle handle) noexcept = 0;
    [[nodiscard]] virtual auto
    GetAccelerationStructureInfo(AccelerationStructureHandle handle) const
        -> Result<AccelerationStructureInfo> = 0;

    // ── Sampler ─────────────────────────────────────────────────────
    [[nodiscard]] virtual auto CreateSampler(const SamplerDesc& desc) -> Result<SamplerHandle> = 0;
    virtual void DestroySampler(SamplerHandle handle) noexcept = 0;

    // ── Bind groups ─────────────────────────────────────────────────
    [[nodiscard]] virtual auto CreateBindGroupLayout(const BindGroupLayoutDesc& desc)
        -> Result<BindGroupLayoutHandle> = 0;
    virtual void DestroyBindGroupLayout(BindGroupLayoutHandle handle) noexcept = 0;

    [[nodiscard]] virtual auto AllocateBindGroup(BindGroupLayoutHandle layout)
        -> Result<BindGroupHandle> = 0;
    [[nodiscard]] virtual auto AllocateIndexedBindGroup(BindGroupLayoutHandle, std::uint32_t)
        -> Result<BindGroupHandle> {
        return Result<BindGroupHandle>::Err(ErrorCode::InvalidData,
                                            "Device has no indexed descriptor reservation",
                                            ErrorSubsystem::Rendering);
    }
    // The version owner unpublishes only after every recording and submitted use retires.
    [[nodiscard]] virtual auto SetIndexedBindGroupPublished(BindGroupHandle, bool) -> Result<void> {
        return Result<void>::Err(ErrorCode::InvalidData, "Device has no indexed bind groups",
                                 ErrorSubsystem::Rendering);
    }
    virtual void FreeBindGroup(BindGroupHandle set) noexcept = 0;

    [[nodiscard]] virtual auto UpdateBindGroup(std::span<const BindGroupWrite> writes)
        -> Result<void> = 0;

    // Err means GPU submission definitely did not occur. Once native submission may have happened,
    // Ok carries either common progress plus a complete per-target fact set or a terminal
    // untrackable disposition.
    [[nodiscard]] virtual auto SubmitAndPresent(PresentationBatch&& batch, CommandList& cmdList)
        -> Result<SubmitPresentationBatchOutcome> = 0;
    // Queue-side timeline waits precede the final Graphics batch without waiting on the host.
    [[nodiscard]] virtual auto SubmitAndPresentAfter(PresentationBatch&& batch,
                                                     CommandList& cmdList,
                                                     std::span<const QueuePoint> waits)
        -> Result<SubmitPresentationBatchOutcome> {
        if (waits.empty())
            return SubmitAndPresent(std::move(batch), cmdList);
        auto canceled = AbortPresentationBatch(std::move(batch));
        if (canceled.IsErr())
            return Result<SubmitPresentationBatchOutcome>::Err(std::move(canceled).TakeError());
        return Result<SubmitPresentationBatchOutcome>::Err(
            ErrorCode::InvalidState, "Presentation queue does not support timeline waits",
            ErrorSubsystem::Rendering);
    }

    [[nodiscard]] virtual auto ReleasePresentationTarget(PresentationTargetHandle target)
        -> Result<PresentationTargetRetirementTicket> = 0;
    [[nodiscard]] virtual auto
    ServicePresentationRetirements(PresentationRetirementServiceMode mode)
        -> Result<PresentationRetirementServiceResult> = 0;
    [[nodiscard]] virtual auto
    IsPresentationTargetRetired(PresentationTargetRetirementTicket ticket) const
        -> Result<bool> = 0;

  protected:
    Device() noexcept = default;
    Device(Device&& other) noexcept
        : queueDeviceGeneration_(std::exchange(other.queueDeviceGeneration_, 0)) {}
    auto operator=(Device&& other) noexcept -> Device& {
        if (this != &other)
            queueDeviceGeneration_ = std::exchange(other.queueDeviceGeneration_, 0);
        return *this;
    }
    [[nodiscard]] auto CreatePresentationBatchToken(std::uint64_t serial) -> PresentationBatch;
    [[nodiscard]] auto ConsumePresentationBatchToken(PresentationBatch&& batch,
                                                     std::uint64_t expectedSerial) -> Result<void>;

  private:
    inline static std::atomic<std::uint64_t> nextQueueDeviceGeneration_{1};
    std::uint64_t queueDeviceGeneration_ =
        nextQueueDeviceGeneration_.fetch_add(1, std::memory_order_relaxed);
};

// Used by native size queries and by command recording. The backend's registry supplies the
// lookup so handles are validated against the same device that records the operation.
template <typename Lookup>
[[nodiscard]] auto
ValidateAccelerationStructureBuildInputs(const AccelerationStructureBuildInputs& inputs,
                                         const DeviceLimits& limits, Lookup&& lookup,
                                         bool sizesOnly = false) -> Result<void> {
    using Kind = AccelerationStructureKind;
    using Flags = AccelerationStructureBuildFlags;
    const auto invalid = [](const char* message) {
        return Result<void>::Err(ErrorCode::InvalidData, message, ErrorSubsystem::Rendering);
    };
    if (inputs.flags != Flags::None && inputs.flags != Flags::PreferFastTrace)
        return invalid("Acceleration structure build requires static build flags");
    if (inputs.kind == Kind::TopLevel) {
        const auto& instances = inputs.instances;
        if (!inputs.triangles.empty() ||
            instances.count > limits.maxAccelerationStructureInstanceCount ||
            instances.offset % kAccelerationStructureInstanceAlignment != 0)
            return invalid("Invalid TLAS instance range or device instance limit exceeded");
        if ((sizesOnly || instances.count == 0) && !instances.buffer.IsValid() &&
            instances.offset == 0)
            return Result<void>::Ok();
        auto result = lookup(instances.buffer);
        if (result.IsErr())
            return Result<void>::Err(std::move(result).TakeError());
        const auto& info = result.Unwrap();
        if (!HasAnyFlag(info.usage, BufferUsage::AccelerationStructureBuildInput) ||
            instances.offset > info.size ||
            (info.size - instances.offset) / kAccelerationStructureInstanceBytes < instances.count)
            return invalid("TLAS instance buffer lacks BuildInput usage or is out of bounds");
        return Result<void>::Ok();
    }
    if (inputs.kind != Kind::BottomLevel || inputs.triangles.empty() ||
        inputs.instances.count != 0 ||
        inputs.triangles.size() > limits.maxAccelerationStructureGeometryCount)
        return invalid("Invalid BLAS geometry count or device geometry limit exceeded");

    std::uint64_t primitives = 0;
    for (const auto& triangles : inputs.triangles) {
        constexpr std::uint64_t positionBytes = 3 * sizeof(float);
        if (triangles.vertexCount == 0 || triangles.indexCount == 0 ||
            triangles.indexCount % 3 != 0 || triangles.vertexStride < positionBytes ||
            (triangles.vertexStride | triangles.positionOffset | triangles.indexOffset) % 4 != 0)
            return invalid(
                "BLAS needs aligned float3 positions and complete uint32 index triangles");
        const auto count = triangles.indexCount / 3;
        if (count > limits.maxAccelerationStructurePrimitiveCount - primitives)
            return invalid("BLAS exceeds the device primitive limit");
        primitives += count;

        auto vertices = lookup(triangles.vertices);
        if (vertices.IsErr())
            return Result<void>::Err(std::move(vertices).TakeError());
        auto indices = lookup(triangles.indices);
        if (indices.IsErr())
            return Result<void>::Err(std::move(indices).TakeError());
        const auto& vb = vertices.Unwrap();
        const auto& ib = indices.Unwrap();
        if (!HasAnyFlag(vb.usage, BufferUsage::AccelerationStructureBuildInput) ||
            !HasAnyFlag(ib.usage, BufferUsage::AccelerationStructureBuildInput) ||
            triangles.positionOffset > vb.size ||
            vb.size - triangles.positionOffset < positionBytes ||
            (vb.size - triangles.positionOffset - positionBytes) / triangles.vertexStride <
                triangles.vertexCount - 1 ||
            triangles.indexOffset > ib.size ||
            (ib.size - triangles.indexOffset) / sizeof(std::uint32_t) < triangles.indexCount)
            return invalid(
                "BLAS vertex or index buffer lacks BuildInput usage or is out of bounds");
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto Validate(const AccelerationStructureInstance& instance) -> Result<void> {
    if (instance.instanceCustomIndex > 0xffffffU || !instance.blas.IsValid() ||
        (static_cast<std::uint8_t>(instance.flags) & ~3U) != 0 ||
        !std::ranges::all_of(instance.objectToBake,
                             [](float value) { return std::isfinite(value); })) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Invalid AS instance transform, 24-bit index, flags, or BLAS",
                                 ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

// Canonical present-capable factory. Adapter enumeration is window-independent;
// presentation support is queried separately for the adapter/window pair.
auto CreateDevice(const Config& config, const AdapterInfo& adapter, const platform::Window& window)
    -> Result<DeviceCreateResult>;

// Convenience overload: enumerate with config, select the default adapter for this window, then
// delegate to the canonical adapter-explicit factory. Backends establish pre-device diagnostics
// during config-aware enumeration before any capability probe creates a native device.
auto CreateDevice(const Config& config, const platform::Window& window)
    -> Result<DeviceCreateResult>;

} // namespace duct::rhi
