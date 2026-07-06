#include "engine/rendering/vulkan/vk_swapchain_policy.h"
#include "engine/rendering/vulkan/vk_swapchain_status.h"

#include <gtest/gtest.h>

namespace {

using duct::rhi::vulkan::detail::CanContinueSwapchainFrame;
using duct::rhi::vulkan::detail::ClassifySwapchainAcquireResult;
using duct::rhi::vulkan::detail::ClassifySwapchainPresentResult;
using duct::rhi::vulkan::detail::ChooseSwapchainPresentMode;
using duct::rhi::vulkan::detail::ChooseSwapchainRequestedImageCount;
using duct::rhi::vulkan::detail::RequestsSwapchainRecreation;
using duct::rhi::vulkan::detail::ResolveSwapchainFrameSlotCount;
using duct::rhi::vulkan::detail::SwapchainResultAction;
using duct::rhi::PresentMode;

TEST(VulkanSwapchainStatus, AcquireSuccessContinuesWithoutRecreation) {
    const auto action = ClassifySwapchainAcquireResult(VK_SUCCESS);

    EXPECT_EQ(action, SwapchainResultAction::ContinueFrame);
    EXPECT_TRUE(CanContinueSwapchainFrame(action));
    EXPECT_FALSE(RequestsSwapchainRecreation(action));
}

TEST(VulkanSwapchainStatus, AcquireSuboptimalContinuesAndRequestsRecreation) {
    const auto action = ClassifySwapchainAcquireResult(VK_SUBOPTIMAL_KHR);

    EXPECT_EQ(action, SwapchainResultAction::ContinueFrameAndRequestRecreation);
    EXPECT_TRUE(CanContinueSwapchainFrame(action));
    EXPECT_TRUE(RequestsSwapchainRecreation(action));
}

TEST(VulkanSwapchainStatus, AcquireOutOfDateStopsAndRequestsRecreation) {
    const auto action = ClassifySwapchainAcquireResult(VK_ERROR_OUT_OF_DATE_KHR);

    EXPECT_EQ(action, SwapchainResultAction::StopFrameAndRequestRecreation);
    EXPECT_FALSE(CanContinueSwapchainFrame(action));
    EXPECT_TRUE(RequestsSwapchainRecreation(action));
}

TEST(VulkanSwapchainStatus, AcquireOtherErrorsFailWithoutRecreationRequest) {
    const auto action = ClassifySwapchainAcquireResult(VK_ERROR_DEVICE_LOST);

    EXPECT_EQ(action, SwapchainResultAction::Fail);
    EXPECT_FALSE(CanContinueSwapchainFrame(action));
    EXPECT_FALSE(RequestsSwapchainRecreation(action));
}

TEST(VulkanSwapchainStatus, PresentSuccessContinuesWithoutRecreation) {
    const auto action = ClassifySwapchainPresentResult(VK_SUCCESS);

    EXPECT_EQ(action, SwapchainResultAction::ContinueFrame);
    EXPECT_TRUE(CanContinueSwapchainFrame(action));
    EXPECT_FALSE(RequestsSwapchainRecreation(action));
}

TEST(VulkanSwapchainStatus, PresentSuboptimalContinuesAndRequestsRecreation) {
    const auto action = ClassifySwapchainPresentResult(VK_SUBOPTIMAL_KHR);

    EXPECT_EQ(action, SwapchainResultAction::ContinueFrameAndRequestRecreation);
    EXPECT_TRUE(CanContinueSwapchainFrame(action));
    EXPECT_TRUE(RequestsSwapchainRecreation(action));
}

TEST(VulkanSwapchainStatus, PresentOutOfDateContinuesAndRequestsRecreation) {
    const auto action = ClassifySwapchainPresentResult(VK_ERROR_OUT_OF_DATE_KHR);

    EXPECT_EQ(action, SwapchainResultAction::ContinueFrameAndRequestRecreation);
    EXPECT_TRUE(CanContinueSwapchainFrame(action));
    EXPECT_TRUE(RequestsSwapchainRecreation(action));
}

TEST(VulkanSwapchainStatus, PresentOtherErrorsFailWithoutRecreationRequest) {
    const auto action = ClassifySwapchainPresentResult(VK_ERROR_DEVICE_LOST);

    EXPECT_EQ(action, SwapchainResultAction::Fail);
    EXPECT_FALSE(CanContinueSwapchainFrame(action));
    EXPECT_FALSE(RequestsSwapchainRecreation(action));
}

TEST(VulkanSwapchainPolicy, PresentModeFallbackUsesFifoWhenImmediateIsUnavailable) {
    constexpr VkPresentModeKHR modes[] = {
        VK_PRESENT_MODE_MAILBOX_KHR,
    };

    EXPECT_EQ(ChooseSwapchainPresentMode(modes, PresentMode::Immediate),
              VK_PRESENT_MODE_FIFO_KHR);
}

TEST(VulkanSwapchainPolicy, RequestedImageCountTracksFramesInFlightBeforeSurfaceClamp) {
    VkSurfaceCapabilitiesKHR capabilities{};
    capabilities.minImageCount = 2;
    capabilities.maxImageCount = 0;

    EXPECT_EQ(ChooseSwapchainRequestedImageCount(capabilities, 4), 4u);
}

TEST(VulkanSwapchainPolicy, FrameSlotCountClampsToAvailableSwapchainImages) {
    EXPECT_EQ(ResolveSwapchainFrameSlotCount(2, 3), 2u);
    EXPECT_EQ(ResolveSwapchainFrameSlotCount(3, 2), 2u);
}

} // namespace
