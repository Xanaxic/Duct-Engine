#pragma once

#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace duct::rhi::vulkan {

class Buffer;
class CommandList;
class DescriptorLayout;
class GraphicsPipeline;
class ComputePipeline;
class Instance;
class PipelineLayout;
class Sampler;
class ShaderModule;
class Swapchain;
class Texture;

struct PresentationImageBinding {
    VkImage image = VK_NULL_HANDLE;
    VkImageView imageView = VK_NULL_HANDLE;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkExtent2D extent{};
    VkFormat format = VK_FORMAT_UNDEFINED;
    Format colorFormat = Format::Undefined;
    bool transferSource = false;
};

// Full Device implementation.
// PIMPL — Vulkan types are hidden from the public RHI header.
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
    // Factory — creates the device and explicitly named primary presentation target.
    static auto Create(const Config& config, const AdapterInfo& adapter,
                       const platform::Window& window) -> Result<DeviceCreateResult>;

    Device() noexcept;
    ~Device() override;

    Device(const Device&) = delete;
    auto operator=(const Device&) -> Device& = delete;
    Device(Device&& other) noexcept;
    auto operator=(Device&& other) noexcept -> Device&;

    // ── Device overrides ──────────────────────────────────────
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
    [[nodiscard]] auto CaptureResourceLeakReport() const -> ResourceLeakReport override;
    [[nodiscard]] auto CaptureDescriptorHeapDiagnostics() const
        -> DescriptorHeapDiagnostics override;
    [[nodiscard]] auto CaptureMemoryBudget() const -> GpuMemoryBudgetSnapshot override;
    [[nodiscard]] auto GetFrameResourceContext() const -> Result<FrameResourceContext> override;
    [[nodiscard]] auto BeginCommandList() -> Result<rhi::CommandList*> override;

    // ── Resource creation ────────────────────────────────────────
    auto CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle> override;
    void DestroyBuffer(BufferHandle handle) noexcept override;
    auto IsBufferReleased(BufferHandle handle) const noexcept -> bool override;
    auto GetPlacedBufferRequirements(const BufferDesc& desc, GpuMemoryDomain domain) const
        -> Result<PlacedResourceRequirements> override;
    auto GetPlacedTextureRequirements(const TextureDesc& desc, GpuMemoryDomain domain) const
        -> Result<PlacedResourceRequirements> override;
    auto MergePlacedRequirements(std::span<const PlacedResourceRequirements> requirements) const
        -> Result<MergedBackingRequirement> override;
    auto AllocateBackingBlock(const BackingBlockDesc& desc) -> Result<BackingBlockHandle> override;
    void ReleaseBackingBlock(BackingBlockHandle handle) noexcept override;
    auto IsBackingBlockReleased(BackingBlockHandle handle) const noexcept -> bool override;
    auto CreatePlacedBuffer(const PlacedBufferDesc& desc) -> Result<BufferHandle> override;
    auto CreatePlacedTexture(const PlacedTextureDesc& desc) -> Result<TextureHandle> override;
    auto GetBufferInfo(BufferHandle handle) const -> Result<BufferInfo> override;
    auto WriteBuffer(BufferHandle handle, std::uint64_t offset, std::span<const std::byte> data)
        -> Result<void> override;
    auto CopyBuffer(BufferHandle src, BufferHandle dst, std::uint64_t srcOffset,
                    std::uint64_t dstOffset, std::uint64_t size) -> Result<void> override;
    auto CopyBufferToTexture(BufferHandle src, TextureHandle dst,
                             const BufferTextureCopyRegion& region) -> Result<void> override;
    auto ExecuteBlockingCopyBatch(std::span<const BlockingCopyCommand> commands)
        -> Result<BlockingCopyBatchCompletion> override;
    auto ReadBuffer(BufferHandle handle, std::uint64_t offset, std::span<std::byte> dst)
        -> Result<void> override;
    auto ReadCompletedBuffer(BufferHandle handle, std::uint64_t offset, std::span<std::byte> dst,
                             const GpuRetirementToken& token) -> Result<void> override;
    auto CopyTextureToBuffer(TextureHandle src, BufferHandle dst,
                             const BufferTextureCopyRegion& region) -> Result<void> override;

    // ── Shader module ────────────────────────────────────────────
    [[nodiscard]] auto QueryPipelineCacheIdentity() const -> Result<PipelineCacheIdentity> override;
    [[nodiscard]] auto InitializePipelineCache(PipelineCacheSeed seed)
        -> Result<PipelineCacheInitReport> override;
    [[nodiscard]] auto ExportPipelineCacheData() -> Result<PipelineCacheExport> override;
    [[nodiscard]] auto GetPipelineCacheStats() const noexcept -> PipelineCacheStats override;

    auto CreateShaderModule(const ShaderModuleDesc& desc) -> Result<ShaderHandle> override;
    void DestroyShaderModule(ShaderHandle handle) noexcept override;

    // ── Pipeline layout ──────────────────────────────────────────
    auto CreatePipelineLayout(const PipelineLayoutDesc& desc) -> Result<PipelineHandle> override;
    void DestroyPipelineLayout(PipelineHandle handle) noexcept override;

    // ── Graphics pipeline ─────────────────────────────────────────
    auto CreateGraphicsPipeline(const GraphicsPipelineDesc& desc)
        -> Result<PipelineHandle> override;
    void DestroyGraphicsPipeline(PipelineHandle handle) noexcept override;
    auto CreateComputePipeline(const ComputePipelineDesc& desc) -> Result<PipelineHandle> override;
    void DestroyComputePipeline(PipelineHandle handle) noexcept override;
    [[nodiscard]] auto GetComputePipeline(PipelineHandle handle)
        -> Result<std::reference_wrapper<ComputePipeline>>;

    // ── Texture / Sampler ────────────────────────────────────────
    auto CreateTexture(const TextureDesc& desc) -> Result<TextureHandle> override;
    void DestroyTexture(TextureHandle handle) noexcept override;
    auto IsTextureReleased(TextureHandle handle) const noexcept -> bool override;
    auto GetTextureInfo(TextureHandle handle) const -> Result<TextureInfo> override;
    [[nodiscard]] auto
    QueryAccelerationStructureBuildSizes(const AccelerationStructureBuildInputs& inputs) const
        -> Result<AccelerationStructureBuildSizes> override;
    [[nodiscard]] auto
    WriteAccelerationStructureInstances(BufferHandle upload, std::uint64_t offset,
                                        std::span<const AccelerationStructureInstance> instances)
        -> Result<void> override;
    auto CreateAccelerationStructure(const AccelerationStructureDesc& desc)
        -> Result<AccelerationStructureHandle> override;
    void DestroyAccelerationStructure(AccelerationStructureHandle handle) noexcept override;
    auto GetAccelerationStructureInfo(AccelerationStructureHandle handle) const
        -> Result<AccelerationStructureInfo> override;
    auto CreateSampler(const SamplerDesc& desc) -> Result<SamplerHandle> override;
    void DestroySampler(SamplerHandle handle) noexcept override;

    // ── Descriptor ───────────────────────────────────────────────
    auto CreateBindGroupLayout(const BindGroupLayoutDesc& desc)
        -> Result<BindGroupLayoutHandle> override;
    void DestroyBindGroupLayout(BindGroupLayoutHandle handle) noexcept override;
    auto AllocateBindGroup(BindGroupLayoutHandle layout) -> Result<BindGroupHandle> override;
    auto AllocateIndexedBindGroup(BindGroupLayoutHandle layout, std::uint32_t version)
        -> Result<BindGroupHandle> override;
    auto SetIndexedBindGroupPublished(BindGroupHandle group, bool published)
        -> Result<void> override;
    void FreeBindGroup(BindGroupHandle set) noexcept override;
    auto UpdateBindGroup(std::span<const BindGroupWrite> writes) -> Result<void> override;

    // ── Submit / Present ─────────────────────────────────────────
    auto SubmitAndPresent(PresentationBatch&& batch, rhi::CommandList& cmdList)
        -> Result<SubmitPresentationBatchOutcome> override;
    [[nodiscard]] auto SubmitAndPresentAfter(PresentationBatch&& batch, rhi::CommandList& cmdList,
                                             std::span<const QueuePoint> waits)
        -> Result<SubmitPresentationBatchOutcome> override;
    [[nodiscard]] auto ReleasePresentationTarget(PresentationTargetHandle target)
        -> Result<PresentationTargetRetirementTicket> override;
    [[nodiscard]] auto ServicePresentationRetirements(PresentationRetirementServiceMode mode)
        -> Result<PresentationRetirementServiceResult> override;
    [[nodiscard]] auto IsPresentationTargetRetired(PresentationTargetRetirementTicket ticket) const
        -> Result<bool> override;

    // ── Vulkan-specific accessors (internal use) ─────────────────
    [[nodiscard]] VkDevice GetVkDevice() const noexcept;
    [[nodiscard]] VkPhysicalDevice GetVkPhysicalDevice() const noexcept;
    [[nodiscard]] VkInstance GetVkInstance() const noexcept;
    [[nodiscard]] std::uint32_t GetGraphicsQueueFamily() const noexcept;
    [[nodiscard]] auto ResolveActivePresentationImage(PresentationTargetHandle target) const
        -> Result<PresentationImageBinding>;
    [[nodiscard]] auto CommitActivePresentationImageLayout(PresentationTargetHandle target,
                                                           VkImageLayout layout) -> Result<void>;

    // Internal accessors for Vulkan backend classes.
    [[nodiscard]] auto GetBuffer(BufferHandle handle) -> Result<std::reference_wrapper<Buffer>>;
    [[nodiscard]] auto GetShaderModule(ShaderHandle handle)
        -> Result<std::reference_wrapper<ShaderModule>>;
    [[nodiscard]] auto GetPipelineLayout(PipelineHandle handle)
        -> Result<std::reference_wrapper<PipelineLayout>>;
    [[nodiscard]] auto GetGraphicsPipeline(PipelineHandle handle)
        -> Result<std::reference_wrapper<GraphicsPipeline>>;
    void ObservePipelineBind(PipelineHandle handle) noexcept;
    [[nodiscard]] auto GetTexture(TextureHandle handle) -> Result<std::reference_wrapper<Texture>>;
    [[nodiscard]] auto GetTextureLayout(TextureHandle handle) const -> Result<VkImageLayout>;
    void SetTextureLayout(TextureHandle handle, VkImageLayout layout) noexcept;
    [[nodiscard]] auto GetSampler(SamplerHandle handle) -> Result<std::reference_wrapper<Sampler>>;
    [[nodiscard]] auto GetDescriptorLayout(BindGroupLayoutHandle handle)
        -> Result<std::reference_wrapper<DescriptorLayout>>;
    [[nodiscard]] auto GetDescriptorSet(BindGroupHandle handle) -> Result<VkDescriptorSet>;
    [[nodiscard]] auto ValidateBindGroupBinding(std::uint32_t groupIndex,
                                                PipelineHandle pipelineLayout,
                                                BindGroupHandle bindGroup)
        -> Result<VkDescriptorSet>;

  private:
    friend class CommandList;
    [[nodiscard]] auto WorkQueueFamily(GpuQueueClass channel) const noexcept -> std::uint32_t;
    friend struct DeviceTestAccess;
    [[nodiscard]] auto RecordAccelerationStructureBuild(VkCommandBuffer commands,
                                                        const AccelerationStructureBuildDesc& desc)
        -> Result<void>;

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::rhi::vulkan
