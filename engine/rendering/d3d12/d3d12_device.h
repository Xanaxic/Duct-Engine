#pragma once

#include "engine/rendering/rhi/rhi_device.h"

#include <memory>

namespace duct::rhi::d3d12 {

class D3D12Device final : public RHIDevice {
  public:
    static auto Create(const RHIConfig& config, const AdapterInfo& adapter,
                       const platform::Window& window) -> Result<RHIDeviceCreateResult>;

    D3D12Device() noexcept;
    ~D3D12Device() override;

    D3D12Device(const D3D12Device&) = delete;
    auto operator=(const D3D12Device&) -> D3D12Device& = delete;
    D3D12Device(D3D12Device&& other) noexcept;
    auto operator=(D3D12Device&& other) noexcept -> D3D12Device&;

    [[nodiscard]] Backend GetBackend() const noexcept override;
    [[nodiscard]] auto GetFeatureProfile() const noexcept -> const RHIFeatureProfile& override;
    [[nodiscard]] auto GetValidationDiagnostics() const noexcept
        -> RhiValidationDiagnosticsHandle override;
    [[nodiscard]] bool IsDeviceLost() const noexcept override;
    [[nodiscard]] auto RegisterDeviceLostObserver(DeviceLostObserverCallback callback)
        -> Result<DeviceLostObserverId> override;
    void UnregisterDeviceLostObserver(DeviceLostObserverId id) noexcept override;

    [[nodiscard]] auto GetPreferredDepthFormat() const noexcept -> Format override;
    [[nodiscard]] auto IsDepthFormatSupported(Format format) const noexcept -> bool override;
    [[nodiscard]] auto CaptureResourceLeakReport() const -> RhiResourceLeakReport override;
    [[nodiscard]] auto CaptureDescriptorHeapDiagnostics() const
        -> RhiDescriptorHeapDiagnostics override;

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
    [[nodiscard]] auto GetCompletedGpuProgress() const noexcept -> GpuProgressValue override;
    [[nodiscard]] auto IsGpuProgressRetired(GpuProgressValue value) const noexcept -> bool override;
    [[nodiscard]] auto IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
        GpuQueueClass queue, const char* debugName) -> Result<GpuRetirementToken> override;
    [[nodiscard]] auto GetFrameResourceContext() const -> Result<FrameResourceContext> override;
    [[nodiscard]] auto BeginCommandList() -> Result<RHICommandList*> override;

    [[nodiscard]] auto CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle> override;
    void DestroyBuffer(BufferHandle handle) noexcept override;
    [[nodiscard]] auto GetPlacedBufferRequirements(const BufferDesc& desc,
                                                   GpuMemoryDomain domain) const
        -> Result<RhiPlacedResourceRequirements> override;
    [[nodiscard]] auto GetPlacedTextureRequirements(const TextureDesc& desc,
                                                    GpuMemoryDomain domain) const
        -> Result<RhiPlacedResourceRequirements> override;
    [[nodiscard]] auto
    MergePlacedRequirements(std::span<const RhiPlacedResourceRequirements> requirements) const
        -> Result<RhiMergedBackingRequirement> override;
    [[nodiscard]] auto AllocateBackingBlock(const RhiBackingBlockDesc& desc)
        -> Result<RhiBackingBlockHandle> override;
    void ReleaseBackingBlock(RhiBackingBlockHandle handle) noexcept override;
    [[nodiscard]] auto CreatePlacedBuffer(const RhiPlacedBufferDesc& desc)
        -> Result<BufferHandle> override;
    [[nodiscard]] auto CreatePlacedTexture(const RhiPlacedTextureDesc& desc)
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
    [[nodiscard]] auto CopyTextureToBuffer(TextureHandle src, BufferHandle dst,
                                           const BufferTextureCopyRegion& region)
        -> Result<void> override;

    [[nodiscard]] auto CreateShaderModule(const ShaderModuleDesc& desc)
        -> Result<ShaderHandle> override;
    void DestroyShaderModule(ShaderHandle handle) noexcept override;
    [[nodiscard]] auto CreatePipelineLayout(const PipelineLayoutDesc& desc)
        -> Result<PipelineHandle> override;
    void DestroyPipelineLayout(PipelineHandle handle) noexcept override;
    [[nodiscard]] auto CreateGraphicsPipeline(const GraphicsPipelineDesc& desc)
        -> Result<PipelineHandle> override;
    void DestroyGraphicsPipeline(PipelineHandle handle) noexcept override;

    [[nodiscard]] auto CreateTexture(const TextureDesc& desc) -> Result<TextureHandle> override;
    void DestroyTexture(TextureHandle handle) noexcept override;
    [[nodiscard]] auto GetTextureInfo(TextureHandle handle) const -> Result<TextureInfo> override;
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
    void FreeBindGroup(BindGroupHandle set) noexcept override;
    [[nodiscard]] auto UpdateBindGroup(std::span<const BindGroupWrite> writes)
        -> Result<void> override;

    [[nodiscard]] auto SubmitAndPresent(PresentationBatch&& batch, RHICommandList& cmdList)
        -> Result<SubmitPresentationBatchOutcome> override;
    [[nodiscard]] auto ReleasePresentationTarget(PresentationTargetHandle target)
        -> Result<PresentationTargetRetirementTicket> override;
    [[nodiscard]] auto ServicePresentationTargetRetirements(PresentationRetirementServiceMode mode)
        -> Result<PresentationRetirementServiceResult> override;
    [[nodiscard]] auto IsPresentationTargetRetired(PresentationTargetRetirementTicket ticket) const
        -> Result<bool> override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::rhi::d3d12
