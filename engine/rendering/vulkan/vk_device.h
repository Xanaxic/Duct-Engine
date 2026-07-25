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

class VulkanBuffer;
class VulkanCommandList;
class VulkanDescriptorLayout;
class VulkanGraphicsPipeline;
class VulkanInstance;
class VulkanPipelineLayout;
class VulkanSampler;
class VulkanShaderModule;
class VulkanSwapchain;
class VulkanTexture;

struct VulkanPresentationImageBinding {
    VkImage image = VK_NULL_HANDLE;
    VkImageView imageView = VK_NULL_HANDLE;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkExtent2D extent{};
    VkFormat format = VK_FORMAT_UNDEFINED;
    Format colorFormat = Format::Undefined;
    bool transferSource = false;
};

// Full VulkanDevice implementation.
// PIMPL — Vulkan types are hidden from the public RHI header.
class VulkanDevice final : public RHIDevice {
  public:
    // Factory — creates the device and explicitly named primary presentation target.
    static auto Create(const RHIConfig& config, const AdapterInfo& adapter,
                       const platform::Window& window) -> Result<RHIDeviceCreateResult>;

    VulkanDevice() noexcept;
    ~VulkanDevice() override;

    VulkanDevice(const VulkanDevice&) = delete;
    auto operator=(const VulkanDevice&) -> VulkanDevice& = delete;
    VulkanDevice(VulkanDevice&& other) noexcept;
    auto operator=(VulkanDevice&& other) noexcept -> VulkanDevice&;

    // ── RHIDevice overrides ──────────────────────────────────────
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
    [[nodiscard]] auto CaptureResourceLeakReport() const -> RhiResourceLeakReport override;
    [[nodiscard]] auto CaptureDescriptorHeapDiagnostics() const
        -> RhiDescriptorHeapDiagnostics override;
    [[nodiscard]] auto GetFrameResourceContext() const -> Result<FrameResourceContext> override;
    [[nodiscard]] auto BeginCommandList() -> Result<RHICommandList*> override;

    // ── Resource creation ────────────────────────────────────────
    auto CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle> override;
    void DestroyBuffer(BufferHandle handle) noexcept override;
    auto GetPlacedBufferRequirements(const BufferDesc& desc, GpuMemoryDomain domain) const
        -> Result<RhiPlacedResourceRequirements> override;
    auto GetPlacedTextureRequirements(const TextureDesc& desc, GpuMemoryDomain domain) const
        -> Result<RhiPlacedResourceRequirements> override;
    auto MergePlacedRequirements(std::span<const RhiPlacedResourceRequirements> requirements) const
        -> Result<RhiMergedBackingRequirement> override;
    auto AllocateBackingBlock(const RhiBackingBlockDesc& desc)
        -> Result<RhiBackingBlockHandle> override;
    void ReleaseBackingBlock(RhiBackingBlockHandle handle) noexcept override;
    auto CreatePlacedBuffer(const RhiPlacedBufferDesc& desc) -> Result<BufferHandle> override;
    auto CreatePlacedTexture(const RhiPlacedTextureDesc& desc) -> Result<TextureHandle> override;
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
    auto CopyTextureToBuffer(TextureHandle src, BufferHandle dst,
                             const BufferTextureCopyRegion& region) -> Result<void> override;

    // ── Shader module ────────────────────────────────────────────
    auto CreateShaderModule(const ShaderModuleDesc& desc) -> Result<ShaderHandle> override;
    void DestroyShaderModule(ShaderHandle handle) noexcept override;

    // ── Pipeline layout ──────────────────────────────────────────
    auto CreatePipelineLayout(const PipelineLayoutDesc& desc) -> Result<PipelineHandle> override;
    void DestroyPipelineLayout(PipelineHandle handle) noexcept override;

    // ── Graphics pipeline ─────────────────────────────────────────
    auto CreateGraphicsPipeline(const GraphicsPipelineDesc& desc)
        -> Result<PipelineHandle> override;
    void DestroyGraphicsPipeline(PipelineHandle handle) noexcept override;

    // ── Texture / Sampler ────────────────────────────────────────
    auto CreateTexture(const TextureDesc& desc) -> Result<TextureHandle> override;
    void DestroyTexture(TextureHandle handle) noexcept override;
    auto GetTextureInfo(TextureHandle handle) const -> Result<TextureInfo> override;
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
    void FreeBindGroup(BindGroupHandle set) noexcept override;
    auto UpdateBindGroup(std::span<const BindGroupWrite> writes) -> Result<void> override;

    // ── Submit / Present ─────────────────────────────────────────
    auto SubmitAndPresent(PresentationBatch&& batch, RHICommandList& cmdList)
        -> Result<SubmitPresentationBatchOutcome> override;
    [[nodiscard]] auto ReleasePresentationTarget(PresentationTargetHandle target)
        -> Result<PresentationTargetRetirementTicket> override;
    [[nodiscard]] auto ServicePresentationTargetRetirements(PresentationRetirementServiceMode mode)
        -> Result<PresentationRetirementServiceResult> override;
    [[nodiscard]] auto IsPresentationTargetRetired(PresentationTargetRetirementTicket ticket) const
        -> Result<bool> override;

    // ── Vulkan-specific accessors (internal use) ─────────────────
    [[nodiscard]] VkDevice GetVkDevice() const noexcept;
    [[nodiscard]] VkPhysicalDevice GetVkPhysicalDevice() const noexcept;
    [[nodiscard]] VkInstance GetVkInstance() const noexcept;
    [[nodiscard]] std::uint32_t GetGraphicsQueueFamily() const noexcept;
    [[nodiscard]] auto ResolveActivePresentationImage(PresentationTargetHandle target) const
        -> Result<VulkanPresentationImageBinding>;
    [[nodiscard]] auto CommitActivePresentationImageLayout(PresentationTargetHandle target,
                                                           VkImageLayout layout) -> Result<void>;

    // Internal accessors for Vulkan backend classes.
    [[nodiscard]] auto GetBuffer(BufferHandle handle)
        -> Result<std::reference_wrapper<VulkanBuffer>>;
    [[nodiscard]] auto GetShaderModule(ShaderHandle handle)
        -> Result<std::reference_wrapper<VulkanShaderModule>>;
    [[nodiscard]] auto GetPipelineLayout(PipelineHandle handle)
        -> Result<std::reference_wrapper<VulkanPipelineLayout>>;
    [[nodiscard]] auto GetGraphicsPipeline(PipelineHandle handle)
        -> Result<std::reference_wrapper<VulkanGraphicsPipeline>>;
    [[nodiscard]] auto GetTexture(TextureHandle handle)
        -> Result<std::reference_wrapper<VulkanTexture>>;
    [[nodiscard]] auto GetTextureLayout(TextureHandle handle) const -> Result<VkImageLayout>;
    void SetTextureLayout(TextureHandle handle, VkImageLayout layout) noexcept;
    [[nodiscard]] auto GetSampler(SamplerHandle handle)
        -> Result<std::reference_wrapper<VulkanSampler>>;
    [[nodiscard]] auto GetDescriptorLayout(BindGroupLayoutHandle handle)
        -> Result<std::reference_wrapper<VulkanDescriptorLayout>>;
    [[nodiscard]] auto GetDescriptorSet(BindGroupHandle handle) -> Result<VkDescriptorSet>;
    [[nodiscard]] auto ValidateBindGroupBinding(std::uint32_t groupIndex,
                                                PipelineHandle pipelineLayout,
                                                BindGroupHandle bindGroup)
        -> Result<VkDescriptorSet>;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::rhi::vulkan
