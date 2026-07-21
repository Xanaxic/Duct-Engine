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

// Temporary backend-private bridge for the v2 single-swapchain product path. The RHI v3 public
// cutover consumes the typed statuses above directly and removes this action vocabulary.
enum class SwapchainResultAction : std::uint8_t {
    ContinueFrame,
    ContinueFrameAndRequestRecreation,
    StopFrameAndRequestRecreation,
    Fail,
};

[[nodiscard]] constexpr auto ClassifySwapchainAcquireResult(VkResult result) noexcept
    -> SwapchainResultAction {
    const auto status = ClassifyVulkanAcquireResult(result);
    if (status.HasAcquiredImage()) {
        if (status.RequestsRecreation()) {
            return SwapchainResultAction::ContinueFrameAndRequestRecreation;
        }
        return SwapchainResultAction::ContinueFrame;
    }
    if (status.disposition == VulkanAcquireDisposition::OutOfDate) {
        return SwapchainResultAction::StopFrameAndRequestRecreation;
    }
    return SwapchainResultAction::Fail;
}

[[nodiscard]] constexpr auto ClassifySwapchainPresentResult(VkResult result) noexcept
    -> SwapchainResultAction {
    const auto status = ClassifyVulkanPresentResult(result);
    if (status.IsPresented()) {
        if (status.RequestsRecreation()) {
            return SwapchainResultAction::ContinueFrameAndRequestRecreation;
        }
        return SwapchainResultAction::ContinueFrame;
    }

    // v2 treats present-time out-of-date as a submitted frame that may retire normally. The v3
    // cutover maps this same typed status to a target-local NotPresented outcome instead.
    if (status.disposition == VulkanPresentDisposition::OutOfDate) {
        return SwapchainResultAction::ContinueFrameAndRequestRecreation;
    }
    return SwapchainResultAction::Fail;
}

[[nodiscard]] constexpr auto CanContinueSwapchainFrame(SwapchainResultAction action) noexcept
    -> bool {
    return action == SwapchainResultAction::ContinueFrame ||
           action == SwapchainResultAction::ContinueFrameAndRequestRecreation;
}

[[nodiscard]] constexpr auto RequestsSwapchainRecreation(SwapchainResultAction action) noexcept
    -> bool {
    return action == SwapchainResultAction::ContinueFrameAndRequestRecreation ||
           action == SwapchainResultAction::StopFrameAndRequestRecreation;
}

} // namespace duct::rhi::vulkan::detail
