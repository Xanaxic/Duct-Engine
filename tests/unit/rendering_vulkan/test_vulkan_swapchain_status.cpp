#include "engine/rendering/vulkan/vk_common.h"
#include "engine/rendering/vulkan/vk_swapchain_policy.h"
#include "engine/rendering/vulkan/vk_swapchain_status.h"

#include <gtest/gtest.h>

namespace {

using duct::rhi::PresentMode;
using duct::rhi::vulkan::MakeVkError;
using duct::rhi::vulkan::detail::CanContinueSwapchainFrame;
using duct::rhi::vulkan::detail::ChooseSwapchainPresentMode;
using duct::rhi::vulkan::detail::ChooseSwapchainRequestedImageCount;
using duct::rhi::vulkan::detail::ClassifySwapchainAcquireResult;
using duct::rhi::vulkan::detail::ClassifySwapchainPresentResult;
using duct::rhi::vulkan::detail::RequestsSwapchainRecreation;
using duct::rhi::vulkan::detail::ResolveSwapchainFrameSlotCount;
using duct::rhi::vulkan::detail::SwapchainResultAction;

TEST(VulkanError, PreservesNativeMetadataAndDistinguishesHostAndDeviceMemory) {
    const auto hostError = MakeVkError("host allocation", VK_ERROR_OUT_OF_HOST_MEMORY);
    EXPECT_EQ(hostError.Code(), duct::ErrorCode::OutOfMemory);
    EXPECT_EQ(hostError.Subsystem(), duct::ErrorSubsystem::Rendering);
    ASSERT_TRUE(hostError.NativeCode().has_value());
    EXPECT_EQ(hostError.NativeCode()->domain, duct::NativeErrorDomain::Vulkan);
    EXPECT_EQ(hostError.NativeCode()->value, VK_ERROR_OUT_OF_HOST_MEMORY);

    const auto deviceError = MakeVkError("device allocation", VK_ERROR_OUT_OF_DEVICE_MEMORY);
    EXPECT_EQ(deviceError.Code(), duct::ErrorCode::OutOfGPUMemory);
    ASSERT_TRUE(deviceError.NativeCode().has_value());
    EXPECT_EQ(deviceError.NativeCode()->value, VK_ERROR_OUT_OF_DEVICE_MEMORY);
}

TEST(VulkanError, UsesOperationFallbackWithoutMaskingSpecificResults) {
    const auto ordinary = MakeVkError("vkCreateSwapchainKHR", VK_ERROR_INITIALIZATION_FAILED,
                                      duct::ErrorCode::SwapchainCreationFailed);
    EXPECT_EQ(ordinary.Code(), duct::ErrorCode::SwapchainCreationFailed);
    EXPECT_EQ(ordinary.Subsystem(), duct::ErrorSubsystem::Rendering);
    ASSERT_TRUE(ordinary.NativeCode().has_value());
    EXPECT_EQ(ordinary.NativeCode()->domain, duct::NativeErrorDomain::Vulkan);

    const auto deviceLost = MakeVkError("vkCreateSwapchainKHR", VK_ERROR_DEVICE_LOST,
                                        duct::ErrorCode::SwapchainCreationFailed);
    EXPECT_EQ(deviceLost.Code(), duct::ErrorCode::DeviceLost);
}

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

    EXPECT_EQ(ChooseSwapchainPresentMode(modes, PresentMode::Immediate), VK_PRESENT_MODE_FIFO_KHR);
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
