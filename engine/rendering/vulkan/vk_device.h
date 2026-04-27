#pragma once

#include "engine/rendering/rhi/rhi_device.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace duct {
namespace rhi {
namespace vulkan {

class VulkanInstance;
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

    // ── Vulkan-specific accessors (internal use) ─────────────────
    [[nodiscard]] VkDevice GetVkDevice() const noexcept;
    [[nodiscard]] VkPhysicalDevice GetVkPhysicalDevice() const noexcept;
    [[nodiscard]] VkInstance GetVkInstance() const noexcept;
    [[nodiscard]] std::uint32_t GetGraphicsQueueFamily() const noexcept;

private:
    VulkanDevice() noexcept;

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace vulkan
} // namespace rhi
} // namespace duct
