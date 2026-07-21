#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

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

} // namespace duct::rhi::vulkan::detail
