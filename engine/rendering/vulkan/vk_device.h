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

namespace detail {

[[nodiscard]] inline auto
ValidateBindGroupLayoutSlotCompatibility(std::span<const BindGroupLayoutHandle> pipelineLayoutSlots,
                                         std::uint32_t groupIndex,
                                         BindGroupLayoutHandle bindGroupLayout) -> Result<void> {
    if (!bindGroupLayout.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetBindGroup: bind group layout handle is invalid");
    }
    if (groupIndex >= pipelineLayoutSlots.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetBindGroup: group index is outside pipeline layout slots");
    }
    if (bindGroupLayout != pipelineLayoutSlots[groupIndex]) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "SetBindGroup: bind group layout does not match pipeline layout slot");
    }
    return Result<void>::Ok();
}

} // namespace detail

// Full VulkanDevice implementation.
// PIMPL — Vulkan types are hidden from the public RHI header.
class VulkanDevice final : public RHIDevice {
  public:
    // Factory — creates instance, device, surface, and swapchain.
    static auto Create(const RHIConfig& config, const AdapterInfo& adapter,
                       const platform::Window& window) -> Result<std::unique_ptr<VulkanDevice>>;

    VulkanDevice() noexcept;
    ~VulkanDevice() override;

    VulkanDevice(const VulkanDevice&) = delete;
    auto operator=(const VulkanDevice&) -> VulkanDevice& = delete;
    VulkanDevice(VulkanDevice&& other) noexcept;
    auto operator=(VulkanDevice&& other) noexcept -> VulkanDevice&;

    // ── RHIDevice overrides ──────────────────────────────────────
    [[nodiscard]] Backend GetBackend() const noexcept override;
    [[nodiscard]] auto GetFeatureProfile() const noexcept -> const RHIFeatureProfile& override;
    [[nodiscard]] bool IsDeviceLost() const noexcept override;
    [[nodiscard]] auto RegisterDeviceLostObserver(DeviceLostObserverCallback callback)
        -> Result<DeviceLostObserverId> override;
    void UnregisterDeviceLostObserver(DeviceLostObserverId id) noexcept override;
    [[nodiscard]] auto GetPreferredDepthFormat() const noexcept -> Format override;
    [[nodiscard]] auto IsDepthFormatSupported(Format format) const noexcept -> bool override;
    auto BeginFrame() -> Result<void> override;
    auto AbortFrame() noexcept -> void override;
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
    void OnFramebufferResize(std::uint32_t width, std::uint32_t height) override;
    [[nodiscard]] auto GetSwapchain() const
        -> Result<std::reference_wrapper<const RHISwapchain>> override;
    [[nodiscard]] auto GetFrameResourceContext() const -> Result<FrameResourceContext> override;
    [[nodiscard]] auto BeginCommandList() -> Result<RHICommandList*> override;

    // ── Resource creation ────────────────────────────────────────
    auto CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle> override;
    void DestroyBuffer(BufferHandle handle) noexcept override;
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
    auto SubmitAndPresent(RHICommandList& cmdList) -> Result<void> override;

    // ── Vulkan-specific accessors (internal use) ─────────────────
    [[nodiscard]] VkDevice GetVkDevice() const noexcept;
    [[nodiscard]] VkPhysicalDevice GetVkPhysicalDevice() const noexcept;
    [[nodiscard]] VkInstance GetVkInstance() const noexcept;
    [[nodiscard]] std::uint32_t GetGraphicsQueueFamily() const noexcept;
    [[nodiscard]] VkFormat GetSwapchainFormat() const noexcept;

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
