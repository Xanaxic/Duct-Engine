#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <limits>
#include <span>

namespace duct::rhi::vulkan::detail {

enum class VulkanAcquireDisposition : std::uint8_t {
    Acquired,
    AcquiredSuboptimal,
    NotReady,
    TimedOut,
    OutOfDate,
    SurfaceLost,
    DeviceLost,
    Failed,
};

struct VulkanAcquireStatus {
    VulkanAcquireDisposition disposition = VulkanAcquireDisposition::Failed;
    VkResult nativeResult = VK_ERROR_UNKNOWN;

    [[nodiscard]] constexpr auto HasAcquiredImage() const noexcept -> bool {
        return disposition == VulkanAcquireDisposition::Acquired ||
               disposition == VulkanAcquireDisposition::AcquiredSuboptimal;
    }

    [[nodiscard]] constexpr auto RequestsRecreation() const noexcept -> bool {
        return disposition == VulkanAcquireDisposition::AcquiredSuboptimal ||
               disposition == VulkanAcquireDisposition::OutOfDate;
    }
};

[[nodiscard]] constexpr auto ClassifyVulkanAcquireResult(VkResult result) noexcept
    -> VulkanAcquireStatus {
    switch (result) {
    case VK_SUCCESS:
        return {.disposition = VulkanAcquireDisposition::Acquired, .nativeResult = result};
    case VK_SUBOPTIMAL_KHR:
        return {
            .disposition = VulkanAcquireDisposition::AcquiredSuboptimal,
            .nativeResult = result,
        };
    case VK_NOT_READY:
        return {.disposition = VulkanAcquireDisposition::NotReady, .nativeResult = result};
    case VK_TIMEOUT:
        return {.disposition = VulkanAcquireDisposition::TimedOut, .nativeResult = result};
    case VK_ERROR_OUT_OF_DATE_KHR:
        return {.disposition = VulkanAcquireDisposition::OutOfDate, .nativeResult = result};
    case VK_ERROR_SURFACE_LOST_KHR:
        return {.disposition = VulkanAcquireDisposition::SurfaceLost, .nativeResult = result};
    case VK_ERROR_DEVICE_LOST:
        return {.disposition = VulkanAcquireDisposition::DeviceLost, .nativeResult = result};
    default:
        return {.disposition = VulkanAcquireDisposition::Failed, .nativeResult = result};
    }
}

enum class VulkanPresentDisposition : std::uint8_t {
    Presented,
    PresentedSuboptimal,
    OutOfDate,
    SurfaceLost,
    DeviceLost,
    Failed,
};

struct VulkanPresentStatus {
    VulkanPresentDisposition disposition = VulkanPresentDisposition::Failed;
    VkResult nativeResult = VK_ERROR_UNKNOWN;

    [[nodiscard]] constexpr auto IsPresented() const noexcept -> bool {
        return disposition == VulkanPresentDisposition::Presented ||
               disposition == VulkanPresentDisposition::PresentedSuboptimal;
    }

    [[nodiscard]] constexpr auto RequestsRecreation() const noexcept -> bool {
        return disposition == VulkanPresentDisposition::PresentedSuboptimal ||
               disposition == VulkanPresentDisposition::OutOfDate;
    }
};

[[nodiscard]] constexpr auto ClassifyVulkanPresentResult(VkResult result) noexcept
    -> VulkanPresentStatus {
    switch (result) {
    case VK_SUCCESS:
        return {.disposition = VulkanPresentDisposition::Presented, .nativeResult = result};
    case VK_SUBOPTIMAL_KHR:
        return {
            .disposition = VulkanPresentDisposition::PresentedSuboptimal,
            .nativeResult = result,
        };
    case VK_ERROR_OUT_OF_DATE_KHR:
        return {.disposition = VulkanPresentDisposition::OutOfDate, .nativeResult = result};
    case VK_ERROR_SURFACE_LOST_KHR:
        return {.disposition = VulkanPresentDisposition::SurfaceLost, .nativeResult = result};
    case VK_ERROR_DEVICE_LOST:
        return {.disposition = VulkanPresentDisposition::DeviceLost, .nativeResult = result};
    default:
        return {.disposition = VulkanPresentDisposition::Failed, .nativeResult = result};
    }
}

// With VkPresentInfoKHR::pResults populated, aggregate WSI statuses describe the highest-priority
// result across the batch while each entry remains authoritative for its own swapchain. Failures
// that cannot be attributed to one surface are batch-global and conservatively override entries.
[[nodiscard]] constexpr auto ResolveVulkanTargetPresentResult(VkResult overallResult,
                                                              VkResult targetResult) noexcept
    -> VkResult {
    switch (overallResult) {
    case VK_SUCCESS:
    case VK_SUBOPTIMAL_KHR:
    case VK_ERROR_OUT_OF_DATE_KHR:
    case VK_ERROR_SURFACE_LOST_KHR:
        return targetResult;
    default:
        return overallResult;
    }
}

[[nodiscard]] constexpr auto VulkanPresentCallQueuedOperations(VkResult overallResult) noexcept
    -> bool {
    switch (overallResult) {
    case VK_SUCCESS:
    case VK_SUBOPTIMAL_KHR:
    case VK_ERROR_OUT_OF_DATE_KHR:
    case VK_ERROR_SURFACE_LOST_KHR:
        return true;
    default:
        return false;
    }
}

enum class VulkanPresentFenceSelectionDisposition : std::uint8_t {
    Ready,
    Grow,
    Busy,
    Failed,
    Invalid,
};

struct VulkanPresentFenceSelection {
    VulkanPresentFenceSelectionDisposition disposition =
        VulkanPresentFenceSelectionDisposition::Invalid;
    std::uint32_t index = std::numeric_limits<std::uint32_t>::max();
    VkResult nativeResult = VK_ERROR_UNKNOWN;
    bool requiresReset = false;

    [[nodiscard]] constexpr auto IsReady() const noexcept -> bool {
        return disposition == VulkanPresentFenceSelectionDisposition::Ready;
    }
};

// Present fences track presentation operations, not swapchain-image identities. A target may use
// any fence that is not pending, a previously pending fence whose host-visible status is now
// signaled, or grow its target-local pool within an explicit budget. VK_NOT_READY is ordinary WSI
// back-pressure and must be resolved before GPU submission.
[[nodiscard]] constexpr auto SelectVulkanPresentFence(std::span<const std::uint8_t> pending,
                                                      std::span<const VkResult> pendingStatuses,
                                                      std::uint32_t maxFenceCount) noexcept
    -> VulkanPresentFenceSelection {
    if (pending.empty() || pending.size() != pendingStatuses.size() ||
        pending.size() > std::numeric_limits<std::uint32_t>::max() ||
        maxFenceCount < pending.size()) {
        return {};
    }
    for (std::size_t index = 0; index < pending.size(); ++index) {
        if (!pending[index]) {
            return {
                .disposition = VulkanPresentFenceSelectionDisposition::Ready,
                .index = static_cast<std::uint32_t>(index),
                .nativeResult = VK_SUCCESS,
                .requiresReset = false,
            };
        }
    }
    for (std::size_t index = 0; index < pendingStatuses.size(); ++index) {
        const VkResult status = pendingStatuses[index];
        if (status == VK_SUCCESS) {
            return {
                .disposition = VulkanPresentFenceSelectionDisposition::Ready,
                .index = static_cast<std::uint32_t>(index),
                .nativeResult = status,
                .requiresReset = true,
            };
        }
        if (status != VK_NOT_READY) {
            return {
                .disposition = VulkanPresentFenceSelectionDisposition::Failed,
                .index = static_cast<std::uint32_t>(index),
                .nativeResult = status,
                .requiresReset = false,
            };
        }
    }
    if (pending.size() < maxFenceCount) {
        return {
            .disposition = VulkanPresentFenceSelectionDisposition::Grow,
            .index = static_cast<std::uint32_t>(pending.size()),
            .nativeResult = VK_NOT_READY,
            .requiresReset = false,
        };
    }
    return {
        .disposition = VulkanPresentFenceSelectionDisposition::Busy,
        .index = std::numeric_limits<std::uint32_t>::max(),
        .nativeResult = VK_NOT_READY,
        .requiresReset = false,
    };
}

[[nodiscard]] constexpr auto
SelectVulkanPresentFence(std::span<const std::uint8_t> pending,
                         std::span<const VkResult> pendingStatuses) noexcept
    -> VulkanPresentFenceSelection {
    if (pending.size() > std::numeric_limits<std::uint32_t>::max()) {
        return {};
    }
    return SelectVulkanPresentFence(pending, pendingStatuses,
                                    static_cast<std::uint32_t>(pending.size()));
}

enum class VulkanSwapchainExtentDisposition : std::uint8_t {
    Usable,
    ZeroExtent,
};

[[nodiscard]] constexpr auto ClassifyVulkanSwapchainExtent(VkExtent2D extent) noexcept
    -> VulkanSwapchainExtentDisposition {
    return extent.width == 0 || extent.height == 0 ? VulkanSwapchainExtentDisposition::ZeroExtent
                                                   : VulkanSwapchainExtentDisposition::Usable;
}

} // namespace duct::rhi::vulkan::detail
