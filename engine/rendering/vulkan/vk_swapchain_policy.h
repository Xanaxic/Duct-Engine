#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>

namespace duct::rhi::vulkan::detail {

[[nodiscard]] inline auto ChooseSwapchainCompositeAlpha(VkCompositeAlphaFlagsKHR supported,
                                                        bool transparentFramebuffer)
    -> Result<VkCompositeAlphaFlagBitsKHR> {
    if (transparentFramebuffer) {
        if ((supported & VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR) != 0) {
            return Result<VkCompositeAlphaFlagBitsKHR>::Ok(
                VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR);
        }
        if ((supported & VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR) != 0) {
            return Result<VkCompositeAlphaFlagBitsKHR>::Ok(VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR);
        }
    } else if ((supported & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) != 0) {
        return Result<VkCompositeAlphaFlagBitsKHR>::Ok(VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR);
    }
    return Result<VkCompositeAlphaFlagBitsKHR>::Err(
        ErrorCode::SwapchainCreationFailed,
        "Vulkan surface does not support the requested framebuffer alpha composition",
        ErrorSubsystem::Rendering);
}

[[nodiscard]] constexpr auto ToVkPresentMode(PresentMode mode) noexcept -> VkPresentModeKHR {
    switch (mode) {
    case PresentMode::Immediate:
        return VK_PRESENT_MODE_IMMEDIATE_KHR;
    case PresentMode::Mailbox:
        return VK_PRESENT_MODE_MAILBOX_KHR;
    case PresentMode::Adaptive:
        return VK_PRESENT_MODE_FIFO_RELAXED_KHR;
    case PresentMode::Fifo:
    default:
        return VK_PRESENT_MODE_FIFO_KHR;
    }
}

[[nodiscard]] constexpr auto ChooseSwapchainPresentMode(std::span<const VkPresentModeKHR> modes,
                                                        PresentMode preferredMode) noexcept
    -> VkPresentModeKHR {
    const VkPresentModeKHR requestedMode = ToVkPresentMode(preferredMode);
    for (const auto mode : modes) {
        if (mode == requestedMode) {
            return requestedMode;
        }
    }

    for (const auto mode : modes) {
        if (mode == VK_PRESENT_MODE_FIFO_KHR) {
            return VK_PRESENT_MODE_FIFO_KHR;
        }
    }

    // Vulkan guarantees FIFO support. Preserve it as the final policy fallback even if a caller
    // passes a mocked or incomplete mode list.
    return VK_PRESENT_MODE_FIFO_KHR;
}

[[nodiscard]] constexpr auto
ChooseSwapchainRequestedImageCount(const VkSurfaceCapabilitiesKHR& capabilities,
                                   std::uint32_t requestedMaxFramesInFlight) noexcept
    -> std::uint32_t {
    const std::uint32_t preferredImageCount = std::max(3u, requestedMaxFramesInFlight);

    std::uint32_t imageCount = std::max(capabilities.minImageCount, preferredImageCount);
    if (capabilities.maxImageCount > 0) {
        imageCount = std::min(imageCount, capabilities.maxImageCount);
    }

    return imageCount;
}

[[nodiscard]] constexpr auto
ResolveSwapchainFrameSlotCount(std::uint32_t actualImageCount,
                               std::uint32_t requestedMaxFramesInFlight) noexcept -> std::uint32_t {
    if (actualImageCount == 0 || requestedMaxFramesInFlight == 0) {
        return 0;
    }

    return std::min(actualImageCount, requestedMaxFramesInFlight);
}

// Initial creation may clamp the device frame ring to the primary target's image count. Once that
// device-global ring exists, target recreation must preserve its slot count even if the recreated
// swapchain exposes a different image count.
[[nodiscard]] constexpr auto ResolvePresentationFrameSlotCount(
    std::uint32_t actualImageCount, std::uint32_t requestedMaxFramesInFlight,
    std::optional<std::uint32_t> frozenDeviceFrameSlotCount) noexcept -> std::uint32_t {
    if (actualImageCount == 0) {
        return 0;
    }
    if (frozenDeviceFrameSlotCount.has_value()) {
        return *frozenDeviceFrameSlotCount;
    }
    return ResolveSwapchainFrameSlotCount(actualImageCount, requestedMaxFramesInFlight);
}

} // namespace duct::rhi::vulkan::detail
