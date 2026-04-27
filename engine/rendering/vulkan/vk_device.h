#pragma once

#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_handles.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace duct {
namespace rhi {
namespace vulkan {

class VulkanBuffer;
class VulkanCommandList;
class VulkanGraphicsPipeline;
class VulkanInstance;
class VulkanPipelineLayout;
class VulkanShaderModule;
class VulkanSwapchain;

// Full VulkanDevice implementation.
// PIMPL — Vulkan types are hidden from the public RHI header.
class VulkanDevice final : public RHIDevice {
public:
    // Factory — creates instance, device, surface, and swapchain.
    static auto Create(const RHIConfig& config,
                       const platform::Window& window) -> Result<std::unique_ptr<VulkanDevice>>;

    ~VulkanDevice() override;

    VulkanDevice(const VulkanDevice&) = delete;
    auto operator=(const VulkanDevice&) -> VulkanDevice& = delete;
    VulkanDevice(VulkanDevice&& other) noexcept;
    auto operator=(VulkanDevice&& other) noexcept -> VulkanDevice&;

    // ── RHIDevice overrides ──────────────────────────────────────
    [[nodiscard]] Backend GetBackend() const noexcept override;
    auto BeginFrame() -> Result<void> override;
    auto ClearAndPresent(const ClearColor& color) -> Result<void> override;
    void WaitIdle() noexcept override;
    void OnFramebufferResize(std::uint32_t width, std::uint32_t height) override;
    [[nodiscard]] const RHISwapchain* GetSwapchain() const noexcept override;
    [[nodiscard]] auto BeginCommandList() -> Result<RHICommandList*> override;

    // ── Vulkan-specific accessors (internal use) ─────────────────
    [[nodiscard]] VkDevice GetVkDevice() const noexcept;
    [[nodiscard]] VkPhysicalDevice GetVkPhysicalDevice() const noexcept;
    [[nodiscard]] VkInstance GetVkInstance() const noexcept;
    [[nodiscard]] std::uint32_t GetGraphicsQueueFamily() const noexcept;
    [[nodiscard]] VkFormat GetSwapchainFormat() const noexcept;

    // Submit a recorded command list and present the result.
    // The command list must have been recorded (Begin/End) for the current frame.
    // After this call, the frame is advanced and the command list is invalidated.
    auto SubmitAndPresent(VulkanCommandList& cmdList) -> Result<void>;

    // ── Resource creation ────────────────────────────────────────
    auto CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle>;
    void DestroyBuffer(BufferHandle handle) noexcept;
    [[nodiscard]] VulkanBuffer* GetBuffer(BufferHandle handle) noexcept;

    // ── Shader module ────────────────────────────────────────────
    auto CreateShaderModule(VkShaderStageFlagBits stage,
                            std::span<const std::byte> spirvBytes,
                            const char* debugName = nullptr) -> Result<ShaderHandle>;
    void DestroyShaderModule(ShaderHandle handle) noexcept;
    [[nodiscard]] VulkanShaderModule* GetShaderModule(ShaderHandle handle) noexcept;

    // ── Pipeline layout ──────────────────────────────────────────
    auto CreatePipelineLayout(const char* debugName = nullptr) -> Result<PipelineHandle>;
    void DestroyPipelineLayout(PipelineHandle handle) noexcept;
    [[nodiscard]] VulkanPipelineLayout* GetPipelineLayout(PipelineHandle handle) noexcept;

    // ── Graphics pipeline ─────────────────────────────────────────
    auto CreateGraphicsPipeline(VkShaderModule vertexShader,
                                VkShaderModule fragmentShader,
                                PipelineHandle pipelineLayoutHandle,
                                VkFormat colorAttachmentFormat,
                                std::uint32_t width,
                                std::uint32_t height,
                                const char* debugName = nullptr) -> Result<PipelineHandle>;
    void DestroyGraphicsPipeline(PipelineHandle handle) noexcept;
    [[nodiscard]] VulkanGraphicsPipeline* GetGraphicsPipeline(PipelineHandle handle) noexcept;

private:
    VulkanDevice() noexcept;

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace vulkan
} // namespace rhi
} // namespace duct
