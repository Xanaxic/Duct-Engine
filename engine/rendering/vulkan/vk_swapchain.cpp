#include "vk_swapchain.h"
#include "vk_common.h"
#include "vk_swapchain_policy.h"
#include "vk_swapchain_status.h"

#include "engine/core/error/assert.h"
#include "engine/core/log/log.h"

#include <algorithm>

namespace duct::rhi::vulkan {

namespace {

[[nodiscard]] auto ChooseSurfaceFormat(VkPhysicalDevice physicalDevice, VkSurfaceKHR surface)
    -> Result<VkSurfaceFormatKHR> {
    std::uint32_t formatCount = 0;
    const VkResult countResult =
        vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &formatCount, nullptr);
    if (countResult != VK_SUCCESS) {
        return Result<VkSurfaceFormatKHR>::Err(
            MakeVkError("vkGetPhysicalDeviceSurfaceFormatsKHR(count)", countResult,
                        ErrorCode::SwapchainCreationFailed));
    }
    if (formatCount == 0) {
        return Result<VkSurfaceFormatKHR>::Err(ErrorCode::SwapchainCreationFailed,
                                               "Vulkan surface exposes no formats",
                                               ErrorSubsystem::Rendering);
    }

    std::vector<VkSurfaceFormatKHR> formats(formatCount);
    const VkResult formatsResult =
        vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &formatCount, formats.data());
    if (formatsResult != VK_SUCCESS) {
        return Result<VkSurfaceFormatKHR>::Err(
            MakeVkError("vkGetPhysicalDeviceSurfaceFormatsKHR(data)", formatsResult,
                        ErrorCode::SwapchainCreationFailed));
    }
    formats.resize(formatCount);

    // Prefer sRGB formats.
    for (const auto& fmt : formats) {
        if (fmt.format == VK_FORMAT_B8G8R8A8_SRGB &&
            fmt.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            return Result<VkSurfaceFormatKHR>::Ok(fmt);
        }
    }

    // Fallback: R8G8B8A8 sRGB
    for (const auto& fmt : formats) {
        if (fmt.format == VK_FORMAT_R8G8B8A8_SRGB &&
            fmt.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            return Result<VkSurfaceFormatKHR>::Ok(fmt);
        }
    }

    return Result<VkSurfaceFormatKHR>::Ok(formats[0]);
}

[[nodiscard]] auto ChoosePresentMode(VkPhysicalDevice physicalDevice, VkSurfaceKHR surface,
                                     PresentMode preferredMode) -> Result<VkPresentModeKHR> {
    std::uint32_t modeCount = 0;
    const VkResult countResult =
        vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice, surface, &modeCount, nullptr);
    if (countResult != VK_SUCCESS) {
        return Result<VkPresentModeKHR>::Err(
            MakeVkError("vkGetPhysicalDeviceSurfacePresentModesKHR(count)", countResult,
                        ErrorCode::SwapchainCreationFailed));
    }
    if (modeCount == 0) {
        return Result<VkPresentModeKHR>::Err(ErrorCode::SwapchainCreationFailed,
                                             "Vulkan surface exposes no present modes",
                                             ErrorSubsystem::Rendering);
    }

    std::vector<VkPresentModeKHR> modes(modeCount);
    const VkResult modesResult = vkGetPhysicalDeviceSurfacePresentModesKHR(
        physicalDevice, surface, &modeCount, modes.data());
    if (modesResult != VK_SUCCESS) {
        return Result<VkPresentModeKHR>::Err(
            MakeVkError("vkGetPhysicalDeviceSurfacePresentModesKHR(data)", modesResult,
                        ErrorCode::SwapchainCreationFailed));
    }
    modes.resize(modeCount);

    return Result<VkPresentModeKHR>::Ok(detail::ChooseSwapchainPresentMode(modes, preferredMode));
}

[[nodiscard]] auto ChooseExtent(const VkSurfaceCapabilitiesKHR& capabilities,
                                std::uint32_t preferredWidth, std::uint32_t preferredHeight)
    -> VkExtent2D {
    if (capabilities.currentExtent.width != 0xFFFFFFFF) {
        // Surface extent is fixed (matches window size).
        return capabilities.currentExtent;
    }

    // Clamp to surface capabilities.
    VkExtent2D extent;
    extent.width = std::clamp(preferredWidth, capabilities.minImageExtent.width,
                              capabilities.maxImageExtent.width);
    extent.height = std::clamp(preferredHeight, capabilities.minImageExtent.height,
                               capabilities.maxImageExtent.height);
    return extent;
}

[[nodiscard]] auto CreateBinarySemaphores(VkDevice device, std::uint32_t count,
                                          const char* operation)
    -> Result<std::vector<VkSemaphore>> {
    if (device == VK_NULL_HANDLE || count == 0) {
        return Result<std::vector<VkSemaphore>>::Err(
            ErrorCode::InvalidData,
            "Vulkan semaphore allocation requires a device and non-zero count",
            ErrorSubsystem::Rendering);
    }

    std::vector<VkSemaphore> semaphores(count, VK_NULL_HANDLE);
    VkSemaphoreCreateInfo semaphoreInfo{};
    semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (std::uint32_t index = 0; index < count; ++index) {
        const VkResult result =
            vkCreateSemaphore(device, &semaphoreInfo, nullptr, &semaphores[index]);
        if (result != VK_SUCCESS) {
            for (VkSemaphore semaphore : semaphores) {
                if (semaphore != VK_NULL_HANDLE) {
                    vkDestroySemaphore(device, semaphore, nullptr);
                }
            }
            return Result<std::vector<VkSemaphore>>::Err(
                MakeVkError(operation, result, ErrorCode::SwapchainCreationFailed));
        }
    }
    return Result<std::vector<VkSemaphore>>::Ok(std::move(semaphores));
}

void DestroySemaphores(VkDevice device, std::vector<VkSemaphore>& semaphores) noexcept {
    if (device != VK_NULL_HANDLE) {
        for (VkSemaphore semaphore : semaphores) {
            if (semaphore != VK_NULL_HANDLE) {
                vkDestroySemaphore(device, semaphore, nullptr);
            }
        }
    }
    semaphores.clear();
}

} // namespace

// ── VulkanSwapchain ─────────────────────────────────────────────

VulkanSwapchain::VulkanSwapchain(
    VkSwapchainKHR swapchain, VkPhysicalDevice physicalDevice, VkDevice device,
    VkSurfaceKHR surface, std::uint32_t graphicsQueueFamily, std::uint32_t presentQueueFamily,
    VkFormat format, VkPresentModeKHR presentMode, VkExtent2D extent, std::vector<VkImage> images,
    std::vector<VkImageView> imageViews, std::vector<VkSemaphore> imageAvailableSemaphores,
    std::vector<VkSemaphore> renderFinishedSemaphores, std::uint32_t frameSyncSlotCount,
    std::uint32_t requestedMaxFramesInFlight, PresentMode preferredPresentMode,
    bool requireTransferSrc, bool transparentFramebuffer)
    : physicalDevice_(physicalDevice), device_(device), surface_(surface),
      graphicsQueueFamily_(graphicsQueueFamily), presentQueueFamily_(presentQueueFamily),
      swapchain_(swapchain), format_(format), presentMode_(presentMode),
      preferredPresentMode_(preferredPresentMode), requireTransferSrc_(requireTransferSrc),
      transparentFramebuffer_(transparentFramebuffer), extent_(extent), images_(std::move(images)),
      imageViews_(std::move(imageViews)),
      imageAvailableSemaphores_(std::move(imageAvailableSemaphores)),
      renderFinishedSemaphores_(std::move(renderFinishedSemaphores)),
      requestedMaxFramesInFlight_(requestedMaxFramesInFlight),
      frameSyncSlotCount_(frameSyncSlotCount) {
    imageLayouts_.assign(images_.size(), VK_IMAGE_LAYOUT_UNDEFINED);
}

VulkanSwapchain::VulkanSwapchain(VulkanSwapchain&& other) noexcept
    : physicalDevice_(other.physicalDevice_), device_(other.device_), surface_(other.surface_),
      graphicsQueueFamily_(other.graphicsQueueFamily_),
      presentQueueFamily_(other.presentQueueFamily_), swapchain_(other.swapchain_),
      format_(other.format_), presentMode_(other.presentMode_),
      preferredPresentMode_(other.preferredPresentMode_),
      requireTransferSrc_(other.requireTransferSrc_),
      transparentFramebuffer_(other.transparentFramebuffer_), extent_(other.extent_),
      images_(std::move(other.images_)), imageViews_(std::move(other.imageViews_)),
      imageLayouts_(std::move(other.imageLayouts_)),
      imageAvailableSemaphores_(std::move(other.imageAvailableSemaphores_)),
      renderFinishedSemaphores_(std::move(other.renderFinishedSemaphores_)),
      requestedMaxFramesInFlight_(other.requestedMaxFramesInFlight_),
      frameSyncSlotCount_(other.frameSyncSlotCount_), currentImageIndex_(other.currentImageIndex_),
      needsRecreation_(other.needsRecreation_), pendingWidth_(other.pendingWidth_),
      pendingHeight_(other.pendingHeight_) {
    other.swapchain_ = VK_NULL_HANDLE;
}

auto VulkanSwapchain::operator=(VulkanSwapchain&& other) noexcept -> VulkanSwapchain& {
    if (this != &other) {
        Destroy();
        physicalDevice_ = other.physicalDevice_;
        device_ = other.device_;
        surface_ = other.surface_;
        graphicsQueueFamily_ = other.graphicsQueueFamily_;
        presentQueueFamily_ = other.presentQueueFamily_;
        swapchain_ = other.swapchain_;
        format_ = other.format_;
        presentMode_ = other.presentMode_;
        extent_ = other.extent_;
        images_ = std::move(other.images_);
        imageViews_ = std::move(other.imageViews_);
        imageLayouts_ = std::move(other.imageLayouts_);
        imageAvailableSemaphores_ = std::move(other.imageAvailableSemaphores_);
        renderFinishedSemaphores_ = std::move(other.renderFinishedSemaphores_);
        requestedMaxFramesInFlight_ = other.requestedMaxFramesInFlight_;
        frameSyncSlotCount_ = other.frameSyncSlotCount_;
        preferredPresentMode_ = other.preferredPresentMode_;
        requireTransferSrc_ = other.requireTransferSrc_;
        transparentFramebuffer_ = other.transparentFramebuffer_;
        currentImageIndex_ = other.currentImageIndex_;
        needsRecreation_ = other.needsRecreation_;
        pendingWidth_ = other.pendingWidth_;
        pendingHeight_ = other.pendingHeight_;
        other.swapchain_ = VK_NULL_HANDLE;
    }
    return *this;
}

VulkanSwapchain::~VulkanSwapchain() {
    Destroy();
}

void VulkanSwapchain::Destroy() {
    if (device_ == VK_NULL_HANDLE)
        return;

    for (auto view : imageViews_) {
        if (view != VK_NULL_HANDLE) {
            vkDestroyImageView(device_, view, nullptr);
        }
    }
    imageViews_.clear();
    images_.clear();

    DestroySemaphores(device_, imageAvailableSemaphores_);
    DestroySemaphores(device_, renderFinishedSemaphores_);

    if (swapchain_ != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(device_, swapchain_, nullptr);
        swapchain_ = VK_NULL_HANDLE;
    }
}

// ── VulkanSwapchain::Create ─────────────────────────────────────

auto VulkanSwapchain::Create(VkPhysicalDevice physicalDevice, VkDevice device, VkSurfaceKHR surface,
                             std::uint32_t graphicsQueueFamily, std::uint32_t presentQueueFamily,
                             std::uint32_t maxFramesInFlight, PresentMode preferredPresentMode,
                             std::uint32_t preferredWidth, std::uint32_t preferredHeight,
                             bool requireTransferSrc,
                             std::optional<std::uint32_t> frozenDeviceFrameSlotCount,
                             bool transparentFramebuffer) -> Result<VulkanSwapchain> {
    bool nativeCreateAttempted = false;
    return CreateTracked(physicalDevice, device, surface, graphicsQueueFamily, presentQueueFamily,
                         maxFramesInFlight, preferredPresentMode, preferredWidth, preferredHeight,
                         requireTransferSrc, VK_NULL_HANDLE, frozenDeviceFrameSlotCount,
                         nativeCreateAttempted, transparentFramebuffer);
}

auto VulkanSwapchain::CreateTracked(
    VkPhysicalDevice physicalDevice, VkDevice device, VkSurfaceKHR surface,
    std::uint32_t graphicsQueueFamily, std::uint32_t presentQueueFamily,
    std::uint32_t maxFramesInFlight, PresentMode preferredPresentMode, std::uint32_t preferredWidth,
    std::uint32_t preferredHeight, bool requireTransferSrc, VkSwapchainKHR oldSwapchain,
    std::optional<std::uint32_t> frozenDeviceFrameSlotCount, bool& nativeCreateAttempted,
    bool transparentFramebuffer) -> Result<VulkanSwapchain> {
    nativeCreateAttempted = false;

    // ── Surface queries ─────────────────────────────────────────
    auto surfaceFormatResult = ChooseSurfaceFormat(physicalDevice, surface);
    if (surfaceFormatResult.IsErr()) {
        return Result<VulkanSwapchain>::Err(std::move(surfaceFormatResult).TakeError());
    }
    auto presentModeResult = ChoosePresentMode(physicalDevice, surface, preferredPresentMode);
    if (presentModeResult.IsErr()) {
        return Result<VulkanSwapchain>::Err(std::move(presentModeResult).TakeError());
    }

    VkSurfaceCapabilitiesKHR capabilities{};
    const VkResult capabilitiesResult =
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice, surface, &capabilities);
    if (capabilitiesResult != VK_SUCCESS) {
        return Result<VulkanSwapchain>::Err(MakeVkError("vkGetPhysicalDeviceSurfaceCapabilitiesKHR",
                                                        capabilitiesResult,
                                                        ErrorCode::SwapchainCreationFailed));
    }

    const VkSurfaceFormatKHR surfaceFormat = std::move(surfaceFormatResult).Unwrap();
    const VkPresentModeKHR presentMode = std::move(presentModeResult).Unwrap();
    const VkExtent2D extent = ChooseExtent(capabilities, preferredWidth, preferredHeight);

    if (detail::ClassifyVulkanSwapchainExtent(extent) ==
        detail::VulkanSwapchainExtentDisposition::ZeroExtent) {
        return Result<VulkanSwapchain>::Err(ErrorCode::SwapchainCreationFailed,
                                            "Swapchain extent is 0 (window minimized?)",
                                            duct::ErrorSubsystem::Rendering);
    }

    if (requireTransferSrc &&
        (capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) == 0) {
        return Result<VulkanSwapchain>::Err(
            ErrorCode::SwapchainCreationFailed,
            "Custom editor chrome requires swapchain TRANSFER_SRC, but the Vulkan surface does "
            "not support it",
            duct::ErrorSubsystem::Rendering);
    }

    const std::uint32_t imageCount =
        detail::ChooseSwapchainRequestedImageCount(capabilities, maxFramesInFlight);

    DUCT_LOG_INFO(log::Category{"Vulkan"},
                  "Creating swapchain: %dx%d, format=%d, presentMode=%d, images=%u", extent.width,
                  extent.height, static_cast<int>(surfaceFormat.format),
                  static_cast<int>(presentMode), imageCount);

    // ── Swapchain create info ───────────────────────────────────
    VkSwapchainCreateInfoKHR createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    createInfo.surface = surface;
    createInfo.minImageCount = imageCount;
    createInfo.imageFormat = surfaceFormat.format;
    createInfo.imageColorSpace = surfaceFormat.colorSpace;
    createInfo.imageExtent = extent;
    createInfo.imageArrayLayers = 1;
    createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (requireTransferSrc) {
        createInfo.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }

    std::uint32_t queueFamilyIndices[] = {graphicsQueueFamily, presentQueueFamily};

    if (graphicsQueueFamily != presentQueueFamily) {
        createInfo.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        createInfo.queueFamilyIndexCount = 2;
        createInfo.pQueueFamilyIndices = queueFamilyIndices;
    } else {
        createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        createInfo.queueFamilyIndexCount = 0;
        createInfo.pQueueFamilyIndices = nullptr;
    }

    createInfo.preTransform = capabilities.currentTransform;
    auto compositeAlpha = detail::ChooseSwapchainCompositeAlpha(
        capabilities.supportedCompositeAlpha, transparentFramebuffer);
    if (compositeAlpha.IsErr()) {
        return Result<VulkanSwapchain>::Err(std::move(compositeAlpha).TakeError());
    }
    createInfo.compositeAlpha = compositeAlpha.Unwrap();
    createInfo.presentMode = presentMode;
    createInfo.clipped = VK_TRUE;
    createInfo.oldSwapchain = oldSwapchain;

    // ── Create swapchain ────────────────────────────────────────
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    nativeCreateAttempted = true;
    const VkResult result = vkCreateSwapchainKHR(device, &createInfo, nullptr, &swapchain);
    if (result != VK_SUCCESS) {
        return Result<VulkanSwapchain>::Err(
            MakeVkError("vkCreateSwapchainKHR", result, ErrorCode::SwapchainCreationFailed));
    }

    // ── Get swapchain images ────────────────────────────────────
    std::uint32_t actualImageCount = 0;
    const VkResult imageCountResult =
        vkGetSwapchainImagesKHR(device, swapchain, &actualImageCount, nullptr);
    if (imageCountResult != VK_SUCCESS) {
        vkDestroySwapchainKHR(device, swapchain, nullptr);
        return Result<VulkanSwapchain>::Err(MakeVkError("vkGetSwapchainImagesKHR(count)",
                                                        imageCountResult,
                                                        ErrorCode::SwapchainCreationFailed));
    }
    if (actualImageCount == 0) {
        vkDestroySwapchainKHR(device, swapchain, nullptr);
        return Result<VulkanSwapchain>::Err(ErrorCode::SwapchainCreationFailed,
                                            "Swapchain exposed zero images",
                                            duct::ErrorSubsystem::Rendering);
    }

    std::vector<VkImage> images(actualImageCount);
    const VkResult imagesResult =
        vkGetSwapchainImagesKHR(device, swapchain, &actualImageCount, images.data());
    if (imagesResult != VK_SUCCESS) {
        vkDestroySwapchainKHR(device, swapchain, nullptr);
        return Result<VulkanSwapchain>::Err(MakeVkError(
            "vkGetSwapchainImagesKHR(data)", imagesResult, ErrorCode::SwapchainCreationFailed));
    }
    images.resize(actualImageCount);

    const std::uint32_t frameSlotCount = detail::ResolvePresentationFrameSyncSlotCount(
        actualImageCount, maxFramesInFlight, frozenDeviceFrameSlotCount);
    if (frameSlotCount == 0) {
        vkDestroySwapchainKHR(device, swapchain, nullptr);
        return Result<VulkanSwapchain>::Err(
            ErrorCode::SwapchainCreationFailed,
            "Swapchain frame slot count resolved to zero after image-count validation",
            duct::ErrorSubsystem::Rendering);
    }
    if (!frozenDeviceFrameSlotCount.has_value() && frameSlotCount < maxFramesInFlight) {
        DUCT_LOG_WARN(log::Category{"Vulkan"},
                      "Clamping frames in flight from %u to %u because swapchain exposes %u images",
                      maxFramesInFlight, frameSlotCount, actualImageCount);
    }

    // ── Create image views ──────────────────────────────────────
    std::vector<VkImageView> imageViews(actualImageCount);
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = surfaceFormat.format;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;

    for (std::uint32_t i = 0; i < actualImageCount; ++i) {
        viewInfo.image = images[i];
        const VkResult viewResult = vkCreateImageView(device, &viewInfo, nullptr, &imageViews[i]);
        if (viewResult != VK_SUCCESS) {
            // Clean up already created views.
            for (std::uint32_t j = 0; j < i; ++j) {
                vkDestroyImageView(device, imageViews[j], nullptr);
            }
            vkDestroySwapchainKHR(device, swapchain, nullptr);
            return Result<VulkanSwapchain>::Err(
                MakeVkError("vkCreateImageView", viewResult, ErrorCode::SwapchainCreationFailed));
        }
    }

    // ── Create target-local acquire/present synchronization ─────
    auto imageAvailableResult = CreateBinarySemaphores(
        device, frameSlotCount, "vkCreateSemaphore(imageAvailable per-target frame slot)");
    if (imageAvailableResult.IsErr()) {
        for (auto view : imageViews) {
            vkDestroyImageView(device, view, nullptr);
        }
        vkDestroySwapchainKHR(device, swapchain, nullptr);
        return Result<VulkanSwapchain>::Err(
            std::move(imageAvailableResult)
                .TakeError()
                .WithContext("while creating Vulkan presentation-target acquire synchronization"));
    }
    std::vector<VkSemaphore> imageAvailableSemaphores = std::move(imageAvailableResult).Unwrap();

    auto renderFinishedResult = CreateBinarySemaphores(
        device, actualImageCount, "vkCreateSemaphore(renderFinished per-target image)");
    if (renderFinishedResult.IsErr()) {
        DestroySemaphores(device, imageAvailableSemaphores);
        for (auto view : imageViews) {
            vkDestroyImageView(device, view, nullptr);
        }
        vkDestroySwapchainKHR(device, swapchain, nullptr);
        return Result<VulkanSwapchain>::Err(
            std::move(renderFinishedResult)
                .TakeError()
                .WithContext("while creating Vulkan presentation-target present synchronization"));
    }
    std::vector<VkSemaphore> renderFinishedSemaphores = std::move(renderFinishedResult).Unwrap();

    DUCT_LOG_INFO(log::Category{"Vulkan"},
                  "Swapchain created: %u images, frameSlots=%u (requested=%u)", actualImageCount,
                  frameSlotCount, maxFramesInFlight);

    return Result<VulkanSwapchain>::Ok(VulkanSwapchain(
        swapchain, physicalDevice, device, surface, graphicsQueueFamily, presentQueueFamily,
        surfaceFormat.format, presentMode, extent, std::move(images), std::move(imageViews),
        std::move(imageAvailableSemaphores), std::move(renderFinishedSemaphores), frameSlotCount,
        maxFramesInFlight, preferredPresentMode, requireTransferSrc, transparentFramebuffer));
}

// ── VulkanSwapchain replacement ─────────────────────────────────

auto VulkanSwapchainReplacementOutcome::DeferredZeroExtent() -> VulkanSwapchainReplacementOutcome {
    return VulkanSwapchainReplacementOutcome(
        VulkanSwapchainReplacementDisposition::DeferredZeroExtent, std::nullopt, std::nullopt);
}

auto VulkanSwapchainReplacementOutcome::Created(VulkanSwapchain replacement)
    -> VulkanSwapchainReplacementOutcome {
    return VulkanSwapchainReplacementOutcome(VulkanSwapchainReplacementDisposition::Created,
                                             std::move(replacement), std::nullopt);
}

auto VulkanSwapchainReplacementOutcome::FailedBeforeOldRetirement(Error error)
    -> VulkanSwapchainReplacementOutcome {
    return VulkanSwapchainReplacementOutcome(
        VulkanSwapchainReplacementDisposition::FailedBeforeOldRetirement, std::nullopt,
        std::move(error));
}

auto VulkanSwapchainReplacementOutcome::FailedAfterOldRetirement(Error error)
    -> VulkanSwapchainReplacementOutcome {
    return VulkanSwapchainReplacementOutcome(
        VulkanSwapchainReplacementDisposition::FailedAfterOldRetirement, std::nullopt,
        std::move(error));
}

auto VulkanSwapchainReplacementOutcome::TakeReplacement() && -> VulkanSwapchain {
    DUCT_ASSERT(disposition_ == VulkanSwapchainReplacementDisposition::Created &&
                    replacement_.has_value(),
                "Vulkan swapchain replacement outcome has no replacement");
    return std::move(*replacement_);
}

auto VulkanSwapchainReplacementOutcome::TakeError() && -> Error {
    DUCT_ASSERT((disposition_ == VulkanSwapchainReplacementDisposition::FailedBeforeOldRetirement ||
                 disposition_ == VulkanSwapchainReplacementDisposition::FailedAfterOldRetirement) &&
                    error_.has_value(),
                "Vulkan swapchain replacement outcome has no error");
    return std::move(*error_);
}

auto VulkanSwapchain::CreateReplacement(std::uint32_t width, std::uint32_t height) const
    -> VulkanSwapchainReplacementOutcome {
    if (width == 0 || height == 0) {
        return VulkanSwapchainReplacementOutcome::DeferredZeroExtent();
    }

    VkSurfaceCapabilitiesKHR capabilities{};
    const VkResult capabilitiesResult =
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice_, surface_, &capabilities);
    if (capabilitiesResult != VK_SUCCESS) {
        return VulkanSwapchainReplacementOutcome::FailedBeforeOldRetirement(
            MakeVkError("vkGetPhysicalDeviceSurfaceCapabilitiesKHR(recreate)", capabilitiesResult,
                        ErrorCode::SwapchainCreationFailed));
    }
    const VkExtent2D recreateExtent = ChooseExtent(capabilities, width, height);
    if (detail::ClassifyVulkanSwapchainExtent(recreateExtent) ==
        detail::VulkanSwapchainExtentDisposition::ZeroExtent) {
        return VulkanSwapchainReplacementOutcome::DeferredZeroExtent();
    }

    bool nativeCreateAttempted = false;
    auto recreated = CreateTracked(
        physicalDevice_, device_, surface_, graphicsQueueFamily_, presentQueueFamily_,
        requestedMaxFramesInFlight_, preferredPresentMode_, width, height, requireTransferSrc_,
        swapchain_, frameSyncSlotCount_, nativeCreateAttempted, transparentFramebuffer_);
    if (recreated.IsErr()) {
        Error error = std::move(recreated).TakeError();
        if (nativeCreateAttempted) {
            return VulkanSwapchainReplacementOutcome::FailedAfterOldRetirement(std::move(error));
        }
        VkSurfaceCapabilitiesKHR retryCapabilities{};
        const VkResult retryResult = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(
            physicalDevice_, surface_, &retryCapabilities);
        if (retryResult == VK_SUCCESS &&
            detail::ClassifyVulkanSwapchainExtent(ChooseExtent(retryCapabilities, width, height)) ==
                detail::VulkanSwapchainExtentDisposition::ZeroExtent) {
            return VulkanSwapchainReplacementOutcome::DeferredZeroExtent();
        }
        return VulkanSwapchainReplacementOutcome::FailedBeforeOldRetirement(std::move(error));
    }
    return VulkanSwapchainReplacementOutcome::Created(std::move(recreated).Unwrap());
}

// ── VulkanSwapchain::AcquireNextImage ───────────────────────────

auto VulkanSwapchain::AcquireNextImage(VkSemaphore imageAvailableSemaphore, VkFence fence,
                                       std::uint64_t timeoutNanoseconds) -> VkResult {
    std::uint32_t imageIndex = 0;
    const VkResult result = vkAcquireNextImageKHR(device_, swapchain_, timeoutNanoseconds,
                                                  imageAvailableSemaphore, fence, &imageIndex);

    const auto status = detail::ClassifyVulkanAcquireResult(result);
    if (status.RequestsRecreation()) {
        needsRecreation_ = true;
    }
    if (status.HasAcquiredImage()) {
        currentImageIndex_ = imageIndex;
        DUCT_ASSERT(currentImageIndex_ < images_.size(),
                    "Acquired swapchain image index must refer to a real swapchain image");
        DUCT_ASSERT(currentImageIndex_ < renderFinishedSemaphores_.size(),
                    "Per-image render-finished semaphores must match swapchain image count");
    }
    return result;
}

VkSemaphore VulkanSwapchain::GetImageAvailableSemaphore(std::uint32_t frameSlot) const noexcept {
    DUCT_ASSERT(imageAvailableSemaphores_.size() == frameSyncSlotCount_,
                "Target acquire semaphores must match the device-global frame-slot count");
    DUCT_ASSERT(frameSlot < imageAvailableSemaphores_.size(),
                "Device-global frame slot must index target acquire synchronization");
    return frameSlot < imageAvailableSemaphores_.size() ? imageAvailableSemaphores_[frameSlot]
                                                        : VK_NULL_HANDLE;
}

VkSemaphore VulkanSwapchain::GetCurrentRenderFinishedSemaphore() const noexcept {
    DUCT_ASSERT(renderFinishedSemaphores_.size() == images_.size(),
                "Per-image render-finished semaphores must match swapchain image count");
    DUCT_ASSERT(currentImageIndex_ < renderFinishedSemaphores_.size(),
                "Current swapchain image index must stay within the per-image semaphore array");
    return currentImageIndex_ < renderFinishedSemaphores_.size()
               ? renderFinishedSemaphores_[currentImageIndex_]
               : VK_NULL_HANDLE;
}

} // namespace duct::rhi::vulkan
