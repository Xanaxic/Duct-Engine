#pragma once

#include "engine/rendering/rhi/rhi_types.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <cstdint>
#include <span>

namespace duct::rhi::vulkan::detail {

[[nodiscard]] constexpr auto ToVkPresentMode(PresentMode mode) noexcept -> VkPresentModeKHR {
    switch (mode) {
    case PresentMode::Immediate:
        return VK_PRESENT_MODE_IMMEDIATE_KHR;
    case PresentMode::Mailbox:
        return VK_PRESENT_MODE_MAILBOX_KHR;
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

[[nodiscard]] constexpr auto ChooseSwapchainRequestedImageCount(
    const VkSurfaceCapabilitiesKHR& capabilities, std::uint32_t requestedMaxFramesInFlight) noexcept
    -> std::uint32_t {
    const std::uint32_t preferredImageCount = std::max(3u, requestedMaxFramesInFlight);

    std::uint32_t imageCount = std::max(capabilities.minImageCount, preferredImageCount);
    if (capabilities.maxImageCount > 0) {
        imageCount = std::min(imageCount, capabilities.maxImageCount);
    }

    return imageCount;
}

[[nodiscard]] constexpr auto ResolveSwapchainFrameSlotCount(
    std::uint32_t actualImageCount, std::uint32_t requestedMaxFramesInFlight) noexcept
    -> std::uint32_t {
    if (actualImageCount == 0 || requestedMaxFramesInFlight == 0) {
        return 0;
    }

    return std::min(actualImageCount, requestedMaxFramesInFlight);
}

} // namespace duct::rhi::vulkan::detail
