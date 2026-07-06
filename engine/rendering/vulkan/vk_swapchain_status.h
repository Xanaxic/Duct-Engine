#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

namespace duct::rhi::vulkan::detail {

enum class SwapchainResultAction : std::uint8_t {
    ContinueFrame,
    ContinueFrameAndRequestRecreation,
    StopFrameAndRequestRecreation,
    Fail,
};

[[nodiscard]] constexpr auto ClassifySwapchainResult(VkResult result) noexcept
    -> SwapchainResultAction {
    switch (result) {
    case VK_SUCCESS:
        return SwapchainResultAction::ContinueFrame;
    case VK_SUBOPTIMAL_KHR:
        return SwapchainResultAction::ContinueFrameAndRequestRecreation;
    case VK_ERROR_OUT_OF_DATE_KHR:
        return SwapchainResultAction::StopFrameAndRequestRecreation;
    default:
        return SwapchainResultAction::Fail;
    }
}

[[nodiscard]] constexpr auto ClassifySwapchainAcquireResult(VkResult result) noexcept
    -> SwapchainResultAction {
    return ClassifySwapchainResult(result);
}

[[nodiscard]] constexpr auto ClassifySwapchainPresentResult(VkResult result) noexcept
    -> SwapchainResultAction {
    // Present out-of-date happens after command submission. The submitted frame still needs
    // normal lifecycle retirement; the next frame recreates the swapchain.
    if (result == VK_ERROR_OUT_OF_DATE_KHR) {
        return SwapchainResultAction::ContinueFrameAndRequestRecreation;
    }
    return ClassifySwapchainResult(result);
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
