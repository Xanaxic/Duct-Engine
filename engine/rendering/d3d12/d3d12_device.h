#pragma once

#include "engine/rendering/rhi/rhi_device.h"

#include <memory>

namespace duct::rhi::d3d12 {

class Device final : public rhi::Device {
  public:
    auto GetTimestampCapabilities(GpuQueueClass queue) const noexcept
        -> TimestampCapabilities override;
    auto ReadTimestampClock(GpuQueueClass queue = GpuQueueClass::Graphics)
        -> Result<TimestampClock> override;
    auto CreateTimestampQueryPool(const TimestampQueryPoolDesc& desc)
        -> Result<TimestampQueryPoolHandle> override;
    void DestroyTimestampQueryPool(TimestampQueryPoolHandle pool) noexcept override;
    auto ReadTimestamps(TimestampQueryPoolHandle pool, std::uint32_t first, std::uint32_t count,
                        std::span<std::uint64_t> out) -> Result<bool> override;
    static auto Create(const Config& config, const AdapterInfo& adapter,
                       const platform::Window& window) -> Result<DeviceCreateResult>;

    Device() noexcept;
    ~Device() override;

    Device(const Device&) = delete;
    auto operator=(const Device&) -> Device& = delete;
    Device(Device&& other) noexcept;
    auto operator=(Device&& other) noexcept -> Device&;

    [[nodiscard]] Backend GetBackend() const noexcept override;
    [[nodiscard]] auto GetFeatureProfile() const noexcept -> const FeatureProfile& override;
    [[nodiscard]] auto GetValidationDiagnostics() const noexcept
        -> ValidationDiagnosticsHandle override;
    [[nodiscard]] bool IsDeviceLost() const noexcept override;
    [[nodiscard]] auto RegisterDeviceLostObserver(DeviceLostObserverCallback callback)
        -> Result<DeviceLostObserverId> override;
    void UnregisterDeviceLostObserver(DeviceLostObserverId id) noexcept override;

    [[nodiscard]] auto GetPreferredDepthFormat() const noexcept -> Format override;
    [[nodiscard]] auto IsDepthFormatSupported(Format format) const noexcept -> bool override;
    [[nodiscard]] auto QueryTextureFormatSupport(Format format) const noexcept
        -> TextureFormatSupport override;
    [[nodiscard]] auto CaptureResourceLeakReport() const -> ResourceLeakReport override;
    [[nodiscard]] auto CaptureDescriptorHeapDiagnostics() const
        -> DescriptorHeapDiagnostics override;
    [[nodiscard]] auto CaptureMemoryBudget() const -> GpuMemoryBudgetSnapshot override;

    [[nodiscard]] auto CreatePresentationTarget(const platform::Window& window,
                                                const PresentationTargetDesc& desc)
        -> Result<PresentationTargetHandle> override;
    [[nodiscard]] auto GetPresentationTargetInfo(PresentationTargetHandle target) const
        -> Result<PresentationTargetInfo> override;
    [[nodiscard]] auto NotifyPresentationTargetExtentChanged(PresentationTargetHandle target,
                                                             std::uint32_t width,
                                                             std::uint32_t height)
        -> Result<void> override;
    [[nodiscard]] auto BeginPresentationBatch(std::span<const PresentationTargetRequest> requests)
        -> Result<BeginPresentationBatchOutcome> override;
    [[nodiscard]] auto AbortPresentationBatch(PresentationBatch&& batch) -> Result<void> override;
    void WaitIdle() noexcept override;
    [[nodiscard]] auto WaitForFrameCompletion(FrameResourceContext context)
        -> Result<void> override;
    [[nodiscard]] auto GetLastSubmittedGpuProgress() const noexcept -> GpuProgressValue override;
    void RetainFrameBatch(std::uint32_t slot, QueuePoint point) noexcept override;
    [[nodiscard]] auto GetQueueTopology() const noexcept -> QueueTopology override;
    [[nodiscard]] auto GetLastSubmittedFrontier() const noexcept -> GpuFrontier override;
    [[nodiscard]] auto GetCompletedFrontier() const noexcept -> GpuFrontier override;
    [[nodiscard]] auto PollCompletedFrontier() -> Result<GpuFrontier> override;
    [[nodiscard]] auto AcquireQueueCommandList(GpuQueueClass channel)
        -> Result<rhi::CommandList*> override;
    [[nodiscard]] auto DiscardQueueCommandList(rhi::CommandList& list) -> Result<void> override;
    [[nodiscard]] auto SubmitQueueBatch(GpuQueueClass channel,
                                        std::span<rhi::CommandList* const> lists,
                                        std::span<const QueuePoint> waits)
        -> Result<SubmitQueueBatchOutcome> override;
    [[nodiscard]] auto GetCompletedGpuProgress() const noexcept -> GpuProgressValue override;
    [[nodiscard]] auto IsGpuProgressRetired(GpuProgressValue value) const noexcept -> bool override;
    [[nodiscard]] auto IssueCompletedRetirementToken(GpuQueueClass queue, const char* debugName)
        -> Result<GpuRetirementToken> override;
    [[nodiscard]] auto GetFrameResourceContext() const -> Result<FrameResourceContext> override;
    [[nodiscard]] auto BeginCommandList() -> Result<CommandList*> override;

    [[nodiscard]] auto CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle> override;
    void DestroyBuffer(BufferHandle handle) noexcept override;
    auto IsBufferReleased(BufferHandle handle) const noexcept -> bool override;
    [[nodiscard]] auto GetPlacedBufferRequirements(const BufferDesc& desc,
                                                   GpuMemoryDomain domain) const
        -> Result<PlacedResourceRequirements> override;
    [[nodiscard]] auto GetPlacedTextureRequirements(const TextureDesc& desc,
                                                    GpuMemoryDomain domain) const
        -> Result<PlacedResourceRequirements> override;
    [[nodiscard]] auto
    MergePlacedRequirements(std::span<const PlacedResourceRequirements> requirements) const
        -> Result<MergedBackingRequirement> override;
    [[nodiscard]] auto AllocateBackingBlock(const BackingBlockDesc& desc)
        -> Result<BackingBlockHandle> override;
    void ReleaseBackingBlock(BackingBlockHandle handle) noexcept override;
    auto IsBackingBlockReleased(BackingBlockHandle handle) const noexcept -> bool override;
    [[nodiscard]] auto CreatePlacedBuffer(const PlacedBufferDesc& desc)
        -> Result<BufferHandle> override;
    [[nodiscard]] auto CreatePlacedTexture(const PlacedTextureDesc& desc)
        -> Result<TextureHandle> override;
    [[nodiscard]] auto GetBufferInfo(BufferHandle handle) const -> Result<BufferInfo> override;
    [[nodiscard]] auto WriteBuffer(BufferHandle handle, std::uint64_t offset,
                                   std::span<const std::byte> data) -> Result<void> override;
    [[nodiscard]] auto CopyBuffer(BufferHandle src, BufferHandle dst, std::uint64_t srcOffset,
                                  std::uint64_t dstOffset, std::uint64_t size)
        -> Result<void> override;
    [[nodiscard]] auto CopyBufferToTexture(BufferHandle src, TextureHandle dst,
                                           const BufferTextureCopyRegion& region)
        -> Result<void> override;
    [[nodiscard]] auto ExecuteBlockingCopyBatch(std::span<const BlockingCopyCommand> commands)
        -> Result<BlockingCopyBatchCompletion> override;
    [[nodiscard]] auto ReadBuffer(BufferHandle handle, std::uint64_t offset,
                                  std::span<std::byte> dst) -> Result<void> override;
    [[nodiscard]] auto ReadCompletedBuffer(BufferHandle handle, std::uint64_t offset,
                                           std::span<std::byte> dst,
                                           const GpuRetirementToken& token)
        -> Result<void> override;
    [[nodiscard]] auto CopyTextureToBuffer(TextureHandle src, BufferHandle dst,
                                           const BufferTextureCopyRegion& region)
        -> Result<void> override;

    [[nodiscard]] auto QueryPipelineCacheIdentity() const -> Result<PipelineCacheIdentity> override;
    [[nodiscard]] auto InitializePipelineCache(PipelineCacheSeed seed)
        -> Result<PipelineCacheInitReport> override;
    [[nodiscard]] auto ExportPipelineCacheData() -> Result<PipelineCacheExport> override;
    [[nodiscard]] auto GetPipelineCacheStats() const noexcept -> PipelineCacheStats override;

    [[nodiscard]] auto CreateShaderModule(const ShaderModuleDesc& desc)
        -> Result<ShaderHandle> override;
    void DestroyShaderModule(ShaderHandle handle) noexcept override;
    [[nodiscard]] auto CreatePipelineLayout(const PipelineLayoutDesc& desc)
        -> Result<PipelineHandle> override;
    void DestroyPipelineLayout(PipelineHandle handle) noexcept override;
    [[nodiscard]] auto CreateGraphicsPipeline(const rhi::GraphicsPipelineDesc& desc)
        -> Result<PipelineHandle> override;
    void DestroyGraphicsPipeline(PipelineHandle handle) noexcept override;
    auto CreateComputePipeline(const ComputePipelineDesc& desc) -> Result<PipelineHandle> override;
    void DestroyComputePipeline(PipelineHandle handle) noexcept override;

    [[nodiscard]] auto CreateTexture(const TextureDesc& desc) -> Result<TextureHandle> override;
    void DestroyTexture(TextureHandle handle) noexcept override;
    auto IsTextureReleased(TextureHandle handle) const noexcept -> bool override;
    [[nodiscard]] auto GetTextureInfo(TextureHandle handle) const -> Result<TextureInfo> override;
    [[nodiscard]] auto
    QueryAccelerationStructureBuildSizes(const AccelerationStructureBuildInputs& inputs) const
        -> Result<AccelerationStructureBuildSizes> override;
    [[nodiscard]] auto
    WriteAccelerationStructureInstances(BufferHandle upload, std::uint64_t offset,
                                        std::span<const AccelerationStructureInstance> instances)
        -> Result<void> override;
    [[nodiscard]] auto CreateAccelerationStructure(const AccelerationStructureDesc& desc)
        -> Result<AccelerationStructureHandle> override;
    void DestroyAccelerationStructure(AccelerationStructureHandle handle) noexcept override;
    [[nodiscard]] auto GetAccelerationStructureInfo(AccelerationStructureHandle handle) const
        -> Result<AccelerationStructureInfo> override;
    [[nodiscard]] auto CreateSampler(const SamplerDesc& desc) -> Result<SamplerHandle> override;
    void DestroySampler(SamplerHandle handle) noexcept override;

    [[nodiscard]] auto CreateBindGroupLayout(const BindGroupLayoutDesc& desc)
        -> Result<BindGroupLayoutHandle> override;
    void DestroyBindGroupLayout(BindGroupLayoutHandle handle) noexcept override;
    [[nodiscard]] auto AllocateBindGroup(BindGroupLayoutHandle layout)
        -> Result<BindGroupHandle> override;
    [[nodiscard]] auto AllocateIndexedBindGroup(BindGroupLayoutHandle layout, std::uint32_t version)
        -> Result<BindGroupHandle> override;
    [[nodiscard]] auto SetIndexedBindGroupPublished(BindGroupHandle group, bool published)
        -> Result<void> override;
    void FreeBindGroup(BindGroupHandle set) noexcept override;
    [[nodiscard]] auto UpdateBindGroup(std::span<const BindGroupWrite> writes)
        -> Result<void> override;

    [[nodiscard]] auto SubmitAndPresent(PresentationBatch&& batch, CommandList& cmdList)
        -> Result<SubmitPresentationBatchOutcome> override;
    [[nodiscard]] auto SubmitAndPresentAfter(PresentationBatch&& batch, CommandList& cmdList,
                                             std::span<const QueuePoint> waits)
        -> Result<SubmitPresentationBatchOutcome> override;
    [[nodiscard]] auto ReleasePresentationTarget(PresentationTargetHandle target)
        -> Result<PresentationTargetRetirementTicket> override;
    [[nodiscard]] auto ServicePresentationRetirements(PresentationRetirementServiceMode mode)
        -> Result<PresentationRetirementServiceResult> override;
    [[nodiscard]] auto IsPresentationTargetRetired(PresentationTargetRetirementTicket ticket) const
        -> Result<bool> override;

  private:
    friend struct DeviceTestAccess;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::rhi::d3d12
