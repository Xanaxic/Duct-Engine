#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <limits>
#include <span>

namespace duct::rhi::vulkan::detail {

enum class AcquireDisposition : std::uint8_t {
    Acquired,
    AcquiredSuboptimal,
    NotReady,
    TimedOut,
    OutOfDate,
    SurfaceLost,
    DeviceLost,
    Failed,
};

struct AcquireStatus {
    AcquireDisposition disposition = AcquireDisposition::Failed;
    VkResult nativeResult = VK_ERROR_UNKNOWN;

    [[nodiscard]] constexpr auto HasAcquiredImage() const noexcept -> bool {
        return disposition == AcquireDisposition::Acquired ||
               disposition == AcquireDisposition::AcquiredSuboptimal;
    }

    [[nodiscard]] constexpr auto RequestsRecreation() const noexcept -> bool {
        return disposition == AcquireDisposition::AcquiredSuboptimal ||
               disposition == AcquireDisposition::OutOfDate;
    }
};

[[nodiscard]] constexpr auto ClassifyAcquireResult(VkResult result) noexcept -> AcquireStatus {
    switch (result) {
    case VK_SUCCESS:
        return {.disposition = AcquireDisposition::Acquired, .nativeResult = result};
    case VK_SUBOPTIMAL_KHR:
        return {
            .disposition = AcquireDisposition::AcquiredSuboptimal,
            .nativeResult = result,
        };
    case VK_NOT_READY:
        return {.disposition = AcquireDisposition::NotReady, .nativeResult = result};
    case VK_TIMEOUT:
        return {.disposition = AcquireDisposition::TimedOut, .nativeResult = result};
    case VK_ERROR_OUT_OF_DATE_KHR:
        return {.disposition = AcquireDisposition::OutOfDate, .nativeResult = result};
    case VK_ERROR_SURFACE_LOST_KHR:
        return {.disposition = AcquireDisposition::SurfaceLost, .nativeResult = result};
    case VK_ERROR_DEVICE_LOST:
        return {.disposition = AcquireDisposition::DeviceLost, .nativeResult = result};
    default:
        return {.disposition = AcquireDisposition::Failed, .nativeResult = result};
    }
}

enum class PresentDisposition : std::uint8_t {
    Presented,
    PresentedSuboptimal,
    OutOfDate,
    SurfaceLost,
    DeviceLost,
    Failed,
};

struct PresentStatus {
    PresentDisposition disposition = PresentDisposition::Failed;
    VkResult nativeResult = VK_ERROR_UNKNOWN;

    [[nodiscard]] constexpr auto IsPresented() const noexcept -> bool {
        return disposition == PresentDisposition::Presented ||
               disposition == PresentDisposition::PresentedSuboptimal;
    }

    [[nodiscard]] constexpr auto RequestsRecreation() const noexcept -> bool {
        return disposition == PresentDisposition::PresentedSuboptimal ||
               disposition == PresentDisposition::OutOfDate;
    }
};

[[nodiscard]] constexpr auto ClassifyPresentResult(VkResult result) noexcept -> PresentStatus {
    switch (result) {
    case VK_SUCCESS:
        return {.disposition = PresentDisposition::Presented, .nativeResult = result};
    case VK_SUBOPTIMAL_KHR:
        return {
            .disposition = PresentDisposition::PresentedSuboptimal,
            .nativeResult = result,
        };
    case VK_ERROR_OUT_OF_DATE_KHR:
        return {.disposition = PresentDisposition::OutOfDate, .nativeResult = result};
    case VK_ERROR_SURFACE_LOST_KHR:
        return {.disposition = PresentDisposition::SurfaceLost, .nativeResult = result};
    case VK_ERROR_DEVICE_LOST:
        return {.disposition = PresentDisposition::DeviceLost, .nativeResult = result};
    default:
        return {.disposition = PresentDisposition::Failed, .nativeResult = result};
    }
}

// With VkPresentInfoKHR::pResults populated, aggregate WSI statuses describe the highest-priority
// result across the batch while each entry remains authoritative for its own swapchain. Failures
// that cannot be attributed to one surface are batch-global and conservatively override entries.
[[nodiscard]] constexpr auto ResolveTargetPresentResult(VkResult overallResult,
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

[[nodiscard]] constexpr auto PresentCallQueuedOperations(VkResult overallResult) noexcept -> bool {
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

enum class PresentFenceSelectionDisposition : std::uint8_t {
    Ready,
    Grow,
    Busy,
    Failed,
    Invalid,
};

struct PresentFenceSelection {
    PresentFenceSelectionDisposition disposition = PresentFenceSelectionDisposition::Invalid;
    std::uint32_t index = std::numeric_limits<std::uint32_t>::max();
    VkResult nativeResult = VK_ERROR_UNKNOWN;
    bool requiresReset = false;

    [[nodiscard]] constexpr auto IsReady() const noexcept -> bool {
        return disposition == PresentFenceSelectionDisposition::Ready;
    }
};

// Present fences track presentation operations, not swapchain-image identities. A target may use
// any fence that is not pending, a previously pending fence whose host-visible status is now
// signaled, or grow its target-local pool within an explicit budget. VK_NOT_READY is ordinary WSI
// back-pressure and must be resolved before GPU submission.
[[nodiscard]] constexpr auto SelectPresentFence(std::span<const std::uint8_t> pending,
                                                std::span<const VkResult> pendingStatuses,
                                                std::uint32_t maxFenceCount) noexcept
    -> PresentFenceSelection {
    if (pending.empty() || pending.size() != pendingStatuses.size() ||
        pending.size() > std::numeric_limits<std::uint32_t>::max() ||
        maxFenceCount < pending.size()) {
        return {};
    }
    for (std::size_t index = 0; index < pending.size(); ++index) {
        if (!pending[index]) {
            return {
                .disposition = PresentFenceSelectionDisposition::Ready,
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
                .disposition = PresentFenceSelectionDisposition::Ready,
                .index = static_cast<std::uint32_t>(index),
                .nativeResult = status,
                .requiresReset = true,
            };
        }
        if (status != VK_NOT_READY) {
            return {
                .disposition = PresentFenceSelectionDisposition::Failed,
                .index = static_cast<std::uint32_t>(index),
                .nativeResult = status,
                .requiresReset = false,
            };
        }
    }
    if (pending.size() < maxFenceCount) {
        return {
            .disposition = PresentFenceSelectionDisposition::Grow,
            .index = static_cast<std::uint32_t>(pending.size()),
            .nativeResult = VK_NOT_READY,
            .requiresReset = false,
        };
    }
    return {
        .disposition = PresentFenceSelectionDisposition::Busy,
        .index = std::numeric_limits<std::uint32_t>::max(),
        .nativeResult = VK_NOT_READY,
        .requiresReset = false,
    };
}

[[nodiscard]] constexpr auto SelectPresentFence(std::span<const std::uint8_t> pending,
                                                std::span<const VkResult> pendingStatuses) noexcept
    -> PresentFenceSelection {
    if (pending.size() > std::numeric_limits<std::uint32_t>::max()) {
        return {};
    }
    return SelectPresentFence(pending, pendingStatuses, static_cast<std::uint32_t>(pending.size()));
}

enum class SwapchainExtentDisposition : std::uint8_t {
    Usable,
    ZeroExtent,
};

[[nodiscard]] constexpr auto ClassifySwapchainExtent(VkExtent2D extent) noexcept
    -> SwapchainExtentDisposition {
    return extent.width == 0 || extent.height == 0 ? SwapchainExtentDisposition::ZeroExtent
                                                   : SwapchainExtentDisposition::Usable;
}

} // namespace duct::rhi::vulkan::detail
