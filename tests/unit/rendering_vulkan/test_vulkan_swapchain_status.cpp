#include "engine/rendering/vulkan/vk_common.h"
#include "engine/rendering/vulkan/vk_frame.h"
#include "engine/rendering/vulkan/vk_swapchain_policy.h"

#include "engine/rendering/vulkan/vk_swapchain_status.h"

#include <gtest/gtest.h>

#include <array>
#include <optional>

namespace {

TEST(VulkanSwapchainAlpha, TransparentRequiresPremultipliedOrWindowSystemComposition) {
    using duct::rhi::vulkan::detail::ChooseSwapchainCompositeAlpha;
    auto premultiplied = ChooseSwapchainCompositeAlpha(
        VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR | VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR, true);
    ASSERT_TRUE(premultiplied.IsOk());
    EXPECT_EQ(premultiplied.Unwrap(), VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR);
    auto inherited = ChooseSwapchainCompositeAlpha(VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR, true);
    ASSERT_TRUE(inherited.IsOk());
    EXPECT_EQ(inherited.Unwrap(), VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR);
    EXPECT_TRUE(ChooseSwapchainCompositeAlpha(VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, true).IsErr());
    auto opaque = ChooseSwapchainCompositeAlpha(VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, false);
    ASSERT_TRUE(opaque.IsOk());
    EXPECT_EQ(opaque.Unwrap(), VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR);
}

using duct::rhi::PresentMode;
using duct::rhi::vulkan::CreateDeviceFrameData;
using duct::rhi::vulkan::MakeVkError;
using duct::rhi::vulkan::detail::AcquireDisposition;
using duct::rhi::vulkan::detail::ChooseSwapchainPresentMode;
using duct::rhi::vulkan::detail::ChooseSwapchainRequestedImageCount;
using duct::rhi::vulkan::detail::ClassifyAcquireResult;
using duct::rhi::vulkan::detail::ClassifyPresentResult;
using duct::rhi::vulkan::detail::ClassifySwapchainExtent;
using duct::rhi::vulkan::detail::PresentCallQueuedOperations;
using duct::rhi::vulkan::detail::PresentDisposition;
using duct::rhi::vulkan::detail::PresentFenceSelectionDisposition;
using duct::rhi::vulkan::detail::ResolvePresentationFrameSlotCount;
using duct::rhi::vulkan::detail::ResolveSwapchainFrameSlotCount;
using duct::rhi::vulkan::detail::ResolveTargetPresentResult;
using duct::rhi::vulkan::detail::SelectPresentFence;
using duct::rhi::vulkan::detail::SwapchainExtentDisposition;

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

TEST(VulkanDeviceFrameRing, RejectsMissingDeviceAndEmptyRing) {
    auto missingDevice = CreateDeviceFrameData(VK_NULL_HANDLE, 0, 2);
    ASSERT_TRUE(missingDevice.IsErr());
    EXPECT_EQ(missingDevice.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyRing = CreateDeviceFrameData(reinterpret_cast<VkDevice>(1), 0, 0);
    ASSERT_TRUE(emptyRing.IsErr());
    EXPECT_EQ(emptyRing.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(VulkanAcquireStatus, SuccessIsTheOnlyOptimalAcquiredImage) {
    const auto status = ClassifyAcquireResult(VK_SUCCESS);

    EXPECT_EQ(status.disposition, AcquireDisposition::Acquired);
    EXPECT_EQ(status.nativeResult, VK_SUCCESS);
    EXPECT_TRUE(status.HasAcquiredImage());
    EXPECT_FALSE(status.RequestsRecreation());
}

TEST(VulkanAcquireStatus, SuboptimalStillAcquiresImageAndRequestsRecreation) {
    const auto status = ClassifyAcquireResult(VK_SUBOPTIMAL_KHR);

    EXPECT_EQ(status.disposition, AcquireDisposition::AcquiredSuboptimal);
    EXPECT_EQ(status.nativeResult, VK_SUBOPTIMAL_KHR);
    EXPECT_TRUE(status.HasAcquiredImage());
    EXPECT_TRUE(status.RequestsRecreation());
}

TEST(VulkanAcquireStatus, NonBlockingUnavailableResultsNeverFabricateImage) {
    const auto notReady = ClassifyAcquireResult(VK_NOT_READY);
    EXPECT_EQ(notReady.disposition, AcquireDisposition::NotReady);
    EXPECT_EQ(notReady.nativeResult, VK_NOT_READY);
    EXPECT_FALSE(notReady.HasAcquiredImage());
    EXPECT_FALSE(notReady.RequestsRecreation());

    const auto timedOut = ClassifyAcquireResult(VK_TIMEOUT);
    EXPECT_EQ(timedOut.disposition, AcquireDisposition::TimedOut);
    EXPECT_EQ(timedOut.nativeResult, VK_TIMEOUT);
    EXPECT_FALSE(timedOut.HasAcquiredImage());
    EXPECT_FALSE(timedOut.RequestsRecreation());
}

TEST(VulkanAcquireStatus, OutOfDateRequestsRecreationWithoutAcquiringImage) {
    const auto status = ClassifyAcquireResult(VK_ERROR_OUT_OF_DATE_KHR);

    EXPECT_EQ(status.disposition, AcquireDisposition::OutOfDate);
    EXPECT_EQ(status.nativeResult, VK_ERROR_OUT_OF_DATE_KHR);
    EXPECT_FALSE(status.HasAcquiredImage());
    EXPECT_TRUE(status.RequestsRecreation());
}

TEST(VulkanAcquireStatus, SurfaceAndDeviceLossRemainDistinct) {
    const auto surfaceLost = ClassifyAcquireResult(VK_ERROR_SURFACE_LOST_KHR);
    EXPECT_EQ(surfaceLost.disposition, AcquireDisposition::SurfaceLost);
    EXPECT_EQ(surfaceLost.nativeResult, VK_ERROR_SURFACE_LOST_KHR);
    EXPECT_FALSE(surfaceLost.HasAcquiredImage());
    EXPECT_FALSE(surfaceLost.RequestsRecreation());

    const auto deviceLost = ClassifyAcquireResult(VK_ERROR_DEVICE_LOST);
    EXPECT_EQ(deviceLost.disposition, AcquireDisposition::DeviceLost);
    EXPECT_EQ(deviceLost.nativeResult, VK_ERROR_DEVICE_LOST);
    EXPECT_FALSE(deviceLost.HasAcquiredImage());
    EXPECT_FALSE(deviceLost.RequestsRecreation());
}

TEST(VulkanAcquireStatus, UnknownFailurePreservesNativeResult) {
    const auto status = ClassifyAcquireResult(VK_ERROR_INITIALIZATION_FAILED);

    EXPECT_EQ(status.disposition, AcquireDisposition::Failed);
    EXPECT_EQ(status.nativeResult, VK_ERROR_INITIALIZATION_FAILED);
    EXPECT_FALSE(status.HasAcquiredImage());
    EXPECT_FALSE(status.RequestsRecreation());
}

TEST(VulkanPresentStatus, SuccessIsPresentedWithoutRecreation) {
    const auto status = ClassifyPresentResult(VK_SUCCESS);

    EXPECT_EQ(status.disposition, PresentDisposition::Presented);
    EXPECT_EQ(status.nativeResult, VK_SUCCESS);
    EXPECT_TRUE(status.IsPresented());
    EXPECT_FALSE(status.RequestsRecreation());
}

TEST(VulkanPresentStatus, SuboptimalIsPresentedAndRequestsRecreation) {
    const auto status = ClassifyPresentResult(VK_SUBOPTIMAL_KHR);

    EXPECT_EQ(status.disposition, PresentDisposition::PresentedSuboptimal);
    EXPECT_EQ(status.nativeResult, VK_SUBOPTIMAL_KHR);
    EXPECT_TRUE(status.IsPresented());
    EXPECT_TRUE(status.RequestsRecreation());
}

TEST(VulkanPresentStatus, OutOfDateIsNotPresentedAndRequestsRecreation) {
    const auto status = ClassifyPresentResult(VK_ERROR_OUT_OF_DATE_KHR);

    EXPECT_EQ(status.disposition, PresentDisposition::OutOfDate);
    EXPECT_EQ(status.nativeResult, VK_ERROR_OUT_OF_DATE_KHR);
    EXPECT_FALSE(status.IsPresented());
    EXPECT_TRUE(status.RequestsRecreation());
}

TEST(VulkanPresentStatus, SurfaceAndDeviceLossRemainDistinct) {
    const auto surfaceLost = ClassifyPresentResult(VK_ERROR_SURFACE_LOST_KHR);
    EXPECT_EQ(surfaceLost.disposition, PresentDisposition::SurfaceLost);
    EXPECT_EQ(surfaceLost.nativeResult, VK_ERROR_SURFACE_LOST_KHR);
    EXPECT_FALSE(surfaceLost.IsPresented());
    EXPECT_FALSE(surfaceLost.RequestsRecreation());

    const auto deviceLost = ClassifyPresentResult(VK_ERROR_DEVICE_LOST);
    EXPECT_EQ(deviceLost.disposition, PresentDisposition::DeviceLost);
    EXPECT_EQ(deviceLost.nativeResult, VK_ERROR_DEVICE_LOST);
    EXPECT_FALSE(deviceLost.IsPresented());
    EXPECT_FALSE(deviceLost.RequestsRecreation());
}

TEST(VulkanPresentStatus, UnknownFailurePreservesNativeResult) {
    const auto status = ClassifyPresentResult(VK_ERROR_INITIALIZATION_FAILED);

    EXPECT_EQ(status.disposition, PresentDisposition::Failed);
    EXPECT_EQ(status.nativeResult, VK_ERROR_INITIALIZATION_FAILED);
    EXPECT_FALSE(status.IsPresented());
    EXPECT_FALSE(status.RequestsRecreation());
}

TEST(VulkanPresentStatus, AggregateSurfaceStatusDoesNotOverwriteSiblingResults) {
    EXPECT_EQ(ResolveTargetPresentResult(VK_ERROR_OUT_OF_DATE_KHR, VK_SUCCESS), VK_SUCCESS);
    EXPECT_EQ(ResolveTargetPresentResult(VK_ERROR_OUT_OF_DATE_KHR, VK_ERROR_OUT_OF_DATE_KHR),
              VK_ERROR_OUT_OF_DATE_KHR);
    EXPECT_EQ(ResolveTargetPresentResult(VK_ERROR_SURFACE_LOST_KHR, VK_SUCCESS), VK_SUCCESS);
    EXPECT_EQ(ResolveTargetPresentResult(VK_SUBOPTIMAL_KHR, VK_SUCCESS), VK_SUCCESS);
}

TEST(VulkanPresentStatus, BatchGlobalFailureOverridesPerTargetPlaceholder) {
    EXPECT_EQ(ResolveTargetPresentResult(VK_ERROR_DEVICE_LOST, VK_SUCCESS), VK_ERROR_DEVICE_LOST);
    EXPECT_EQ(ResolveTargetPresentResult(VK_ERROR_OUT_OF_HOST_MEMORY, VK_SUCCESS),
              VK_ERROR_OUT_OF_HOST_MEMORY);
}

TEST(VulkanPresentStatus, WsiQueueUseIsIndependentFromPresentedReadiness) {
    EXPECT_TRUE(PresentCallQueuedOperations(VK_SUCCESS));
    EXPECT_TRUE(PresentCallQueuedOperations(VK_SUBOPTIMAL_KHR));
    EXPECT_TRUE(PresentCallQueuedOperations(VK_ERROR_OUT_OF_DATE_KHR));
    EXPECT_TRUE(PresentCallQueuedOperations(VK_ERROR_SURFACE_LOST_KHR));
    EXPECT_FALSE(PresentCallQueuedOperations(VK_ERROR_OUT_OF_HOST_MEMORY));
    EXPECT_FALSE(PresentCallQueuedOperations(VK_ERROR_DEVICE_LOST));
}

TEST(VulkanPresentFencePool, PrefersNeverSubmittedFenceWithoutHostReset) {
    constexpr std::array<std::uint8_t, 3> pending = {1, 0, 1};
    constexpr std::array statuses = {VK_NOT_READY, VK_ERROR_UNKNOWN, VK_SUCCESS};

    constexpr auto selection = SelectPresentFence(pending, statuses);

    EXPECT_EQ(selection.disposition, PresentFenceSelectionDisposition::Ready);
    EXPECT_EQ(selection.index, 1U);
    EXPECT_FALSE(selection.requiresReset);
}

TEST(VulkanPresentFencePool, ReclaimsSignaledFenceInsteadOfRejectingReacquiredImage) {
    constexpr std::array<std::uint8_t, 3> pending = {1, 1, 1};
    constexpr std::array statuses = {VK_NOT_READY, VK_SUCCESS, VK_NOT_READY};

    constexpr auto selection = SelectPresentFence(pending, statuses);

    EXPECT_EQ(selection.disposition, PresentFenceSelectionDisposition::Ready);
    EXPECT_EQ(selection.index, 1U);
    EXPECT_TRUE(selection.requiresReset);
}

TEST(VulkanPresentFencePool, ReportsOrdinaryBackPressureWhenEveryPresentIsPending) {
    constexpr std::array<std::uint8_t, 2> pending = {1, 1};
    constexpr std::array statuses = {VK_NOT_READY, VK_NOT_READY};

    constexpr auto selection = SelectPresentFence(pending, statuses);

    EXPECT_EQ(selection.disposition, PresentFenceSelectionDisposition::Busy);
    EXPECT_FALSE(selection.IsReady());
    EXPECT_EQ(selection.nativeResult, VK_NOT_READY);
}

TEST(VulkanPresentFencePool, GrowsWithinBudgetInsteadOfStallingVisibleTargets) {
    constexpr std::array<std::uint8_t, 2> pending = {1, 1};
    constexpr std::array statuses = {VK_NOT_READY, VK_NOT_READY};

    constexpr auto selection = SelectPresentFence(pending, statuses, 8);

    EXPECT_EQ(selection.disposition, PresentFenceSelectionDisposition::Grow);
    EXPECT_EQ(selection.index, 2U);
    EXPECT_FALSE(selection.IsReady());
}

TEST(VulkanPresentFencePool, RejectsBudgetSmallerThanExistingPool) {
    constexpr std::array<std::uint8_t, 2> pending = {1, 1};
    constexpr std::array statuses = {VK_NOT_READY, VK_NOT_READY};

    constexpr auto selection = SelectPresentFence(pending, statuses, 1);

    EXPECT_EQ(selection.disposition, PresentFenceSelectionDisposition::Invalid);
}

TEST(VulkanPresentFencePool, PreservesNativeProbeFailure) {
    constexpr std::array<std::uint8_t, 2> pending = {1, 1};
    constexpr std::array statuses = {VK_NOT_READY, VK_ERROR_DEVICE_LOST};

    constexpr auto selection = SelectPresentFence(pending, statuses);

    EXPECT_EQ(selection.disposition, PresentFenceSelectionDisposition::Failed);
    EXPECT_EQ(selection.index, 1U);
    EXPECT_EQ(selection.nativeResult, VK_ERROR_DEVICE_LOST);
}

TEST(VulkanPresentFencePool, RejectsMismatchedStorage) {
    constexpr std::array<std::uint8_t, 2> pending = {1, 0};
    constexpr std::array statuses = {VK_NOT_READY};

    constexpr auto selection = SelectPresentFence(pending, statuses);

    EXPECT_EQ(selection.disposition, PresentFenceSelectionDisposition::Invalid);
    EXPECT_FALSE(selection.IsReady());
}

TEST(VulkanSwapchainStatus, ClassifiesMinimizedSurfaceExtentAsDeferredAvailability) {
    EXPECT_EQ(ClassifySwapchainExtent(VkExtent2D{.width = 0, .height = 720}),
              SwapchainExtentDisposition::ZeroExtent);
    EXPECT_EQ(ClassifySwapchainExtent(VkExtent2D{.width = 1280, .height = 0}),
              SwapchainExtentDisposition::ZeroExtent);
    EXPECT_EQ(ClassifySwapchainExtent(VkExtent2D{.width = 1280, .height = 720}),
              SwapchainExtentDisposition::Usable);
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

TEST(VulkanSwapchainPolicy, InitialPresentationSyncSlotsFollowResolvedDeviceRing) {
    EXPECT_EQ(ResolvePresentationFrameSlotCount(2, 3, std::nullopt), 2u);
    EXPECT_EQ(ResolvePresentationFrameSlotCount(3, 2, std::nullopt), 2u);
}

TEST(VulkanSwapchainPolicy, RecreatedTargetPreservesFrozenDeviceFrameRing) {
    EXPECT_EQ(ResolvePresentationFrameSlotCount(2, 3, 3u), 3u);
    EXPECT_EQ(ResolvePresentationFrameSlotCount(4, 3, 3u), 3u);
    EXPECT_EQ(ResolvePresentationFrameSlotCount(0, 3, 3u), 0u);
    EXPECT_EQ(ResolvePresentationFrameSlotCount(2, 3, 0u), 0u);
}

} // namespace
