#include "vk_swapchain.h"
#include "vk_common.h"
#include "vk_frame.h"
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

} // namespace

// ── VulkanSwapchain ─────────────────────────────────────────────

VulkanSwapchain::VulkanSwapchain(
    VkSwapchainKHR swapchain, VkPhysicalDevice physicalDevice, VkDevice device,
    VkSurfaceKHR surface, std::uint32_t graphicsQueueFamily, std::uint32_t presentQueueFamily,
    VkFormat format, VkPresentModeKHR presentMode, VkExtent2D extent, std::vector<VkImage> images,
    std::vector<VkImageView> imageViews, std::vector<VkSemaphore> renderFinishedSemaphores,
    std::vector<VulkanFrameData> frames, std::uint32_t maxFramesInFlight,
    std::uint32_t requestedMaxFramesInFlight, PresentMode preferredPresentMode,
    bool requireTransferSrc)
    : physicalDevice_(physicalDevice), device_(device), surface_(surface),
      graphicsQueueFamily_(graphicsQueueFamily), presentQueueFamily_(presentQueueFamily),
      swapchain_(swapchain), format_(format), presentMode_(presentMode),
      preferredPresentMode_(preferredPresentMode), requireTransferSrc_(requireTransferSrc),
      extent_(extent), images_(std::move(images)), imageViews_(std::move(imageViews)),
      renderFinishedSemaphores_(std::move(renderFinishedSemaphores)), frames_(std::move(frames)),
      requestedMaxFramesInFlight_(requestedMaxFramesInFlight),
      maxFramesInFlight_(maxFramesInFlight) {
    imageLayouts_.assign(images_.size(), VK_IMAGE_LAYOUT_UNDEFINED);
}

VulkanSwapchain::VulkanSwapchain(VulkanSwapchain&& other) noexcept
    : physicalDevice_(other.physicalDevice_), device_(other.device_), surface_(other.surface_),
      graphicsQueueFamily_(other.graphicsQueueFamily_),
      presentQueueFamily_(other.presentQueueFamily_), swapchain_(other.swapchain_),
      format_(other.format_), presentMode_(other.presentMode_),
      preferredPresentMode_(other.preferredPresentMode_),
      requireTransferSrc_(other.requireTransferSrc_), extent_(other.extent_),
      images_(std::move(other.images_)), imageViews_(std::move(other.imageViews_)),
      imageLayouts_(std::move(other.imageLayouts_)),
      renderFinishedSemaphores_(std::move(other.renderFinishedSemaphores_)),
      frames_(std::move(other.frames_)),
      requestedMaxFramesInFlight_(other.requestedMaxFramesInFlight_),
      maxFramesInFlight_(other.maxFramesInFlight_), currentFrame_(other.currentFrame_),
      currentImageIndex_(other.currentImageIndex_), needsRecreation_(other.needsRecreation_),
      pendingWidth_(other.pendingWidth_), pendingHeight_(other.pendingHeight_) {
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
        renderFinishedSemaphores_ = std::move(other.renderFinishedSemaphores_);
        frames_ = std::move(other.frames_);
        requestedMaxFramesInFlight_ = other.requestedMaxFramesInFlight_;
        maxFramesInFlight_ = other.maxFramesInFlight_;
        preferredPresentMode_ = other.preferredPresentMode_;
        requireTransferSrc_ = other.requireTransferSrc_;
        currentFrame_ = other.currentFrame_;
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

    if (!frames_.empty()) {
        DestroyFrameData(device_, frames_);
        frames_.clear();
    }

    for (auto view : imageViews_) {
        if (view != VK_NULL_HANDLE) {
            vkDestroyImageView(device_, view, nullptr);
        }
    }
    imageViews_.clear();
    images_.clear();

    for (auto sem : renderFinishedSemaphores_) {
        if (sem != VK_NULL_HANDLE) {
            vkDestroySemaphore(device_, sem, nullptr);
        }
    }
    renderFinishedSemaphores_.clear();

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
                             bool requireTransferSrc, VkSwapchainKHR oldSwapchain)
    -> Result<VulkanSwapchain> {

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

    if (extent.width == 0 || extent.height == 0) {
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
    createInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    createInfo.presentMode = presentMode;
    createInfo.clipped = VK_TRUE;
    createInfo.oldSwapchain = oldSwapchain;

    // ── Create swapchain ────────────────────────────────────────
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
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

    const std::uint32_t frameSlotCount =
        detail::ResolveSwapchainFrameSlotCount(actualImageCount, maxFramesInFlight);
    if (frameSlotCount == 0) {
        vkDestroySwapchainKHR(device, swapchain, nullptr);
        return Result<VulkanSwapchain>::Err(
            ErrorCode::SwapchainCreationFailed,
            "Swapchain frame slot count resolved to zero after image-count validation",
            duct::ErrorSubsystem::Rendering);
    }
    if (frameSlotCount < maxFramesInFlight) {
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

    // ── Create per-image render finished semaphores ──────────────
    std::vector<VkSemaphore> renderFinishedSemaphores(actualImageCount);
    VkSemaphoreCreateInfo semaphoreInfo{};
    semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (std::uint32_t i = 0; i < actualImageCount; ++i) {
        const VkResult semResult =
            vkCreateSemaphore(device, &semaphoreInfo, nullptr, &renderFinishedSemaphores[i]);
        if (semResult != VK_SUCCESS) {
            for (std::uint32_t j = 0; j < i; ++j) {
                vkDestroySemaphore(device, renderFinishedSemaphores[j], nullptr);
            }
            for (auto view : imageViews) {
                vkDestroyImageView(device, view, nullptr);
            }
            vkDestroySwapchainKHR(device, swapchain, nullptr);
            return Result<VulkanSwapchain>::Err(
                MakeVkError("vkCreateSemaphore(renderFinished per-image)", semResult,
                            ErrorCode::SwapchainCreationFailed));
        }
    }

    // ── Create per-frame resources ──────────────────────────────
    auto framesResult = CreateFrameData(device, graphicsQueueFamily, frameSlotCount);
    if (framesResult.IsErr()) {
        for (auto sem : renderFinishedSemaphores) {
            if (sem != VK_NULL_HANDLE) {
                vkDestroySemaphore(device, sem, nullptr);
            }
        }
        for (auto view : imageViews) {
            vkDestroyImageView(device, view, nullptr);
        }
        vkDestroySwapchainKHR(device, swapchain, nullptr);
        return Result<VulkanSwapchain>::Err(
            std::move(framesResult)
                .TakeError()
                .WithContext("while creating Vulkan swapchain frame resources"));
    }

    DUCT_LOG_INFO(log::Category{"Vulkan"},
                  "Swapchain created: %u images, frameSlots=%u (requested=%u)", actualImageCount,
                  frameSlotCount, maxFramesInFlight);

    return Result<VulkanSwapchain>::Ok(VulkanSwapchain(
        swapchain, physicalDevice, device, surface, graphicsQueueFamily, presentQueueFamily,
        surfaceFormat.format, presentMode, extent, std::move(images), std::move(imageViews),
        std::move(renderFinishedSemaphores), std::move(framesResult).Unwrap(), frameSlotCount,
        maxFramesInFlight, preferredPresentMode, requireTransferSrc));
}

// ── VulkanSwapchain::Recreate ───────────────────────────────────

auto VulkanSwapchain::Recreate(std::uint32_t width, std::uint32_t height) -> Result<void> {
    if (width == 0 || height == 0) {
        // Minimized — defer recreation.
        needsRecreation_ = true;
        pendingWidth_ = width;
        pendingHeight_ = height;
        return Result<void>::Err(ErrorCode::SwapchainCreationFailed,
                                 "Cannot recreate swapchain with zero-sized framebuffer",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto recreated = Create(physicalDevice_, device_, surface_, graphicsQueueFamily_,
                            presentQueueFamily_, requestedMaxFramesInFlight_, preferredPresentMode_,
                            width, height, requireTransferSrc_, swapchain_);
    if (recreated.IsErr()) {
        return Result<void>::Err(std::move(recreated).TakeError());
    }

    *this = std::move(recreated).Unwrap();
    needsRecreation_ = false;
    pendingWidth_ = 0;
    pendingHeight_ = 0;

    return Result<void>::Ok();
}

// ── VulkanSwapchain::AcquireNextImage ───────────────────────────

auto VulkanSwapchain::AcquireNextImage(VkSemaphore imageAvailableSemaphore, VkFence fence)
    -> Result<std::uint32_t> {
    std::uint32_t imageIndex = 0;
    const VkResult result = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX,
                                                  imageAvailableSemaphore, fence, &imageIndex);

    const auto action = detail::ClassifySwapchainAcquireResult(result);
    if (detail::RequestsSwapchainRecreation(action)) {
        needsRecreation_ = true;
    }
    if (!detail::CanContinueSwapchainFrame(action)) {
        if (action == detail::SwapchainResultAction::StopFrameAndRequestRecreation) {
            return Result<std::uint32_t>::Err(ErrorCode::SwapchainOutOfDate,
                                              "Swapchain out of date",
                                              duct::ErrorSubsystem::Rendering);
        }
        return Result<std::uint32_t>::Err(MakeVkError("vkAcquireNextImageKHR", result));
    }

    currentImageIndex_ = imageIndex;
    DUCT_ASSERT(currentImageIndex_ < images_.size(),
                "Acquired swapchain image index must refer to a real swapchain image");
    DUCT_ASSERT(currentImageIndex_ < renderFinishedSemaphores_.size(),
                "Per-image render-finished semaphores must match swapchain image count");
    return Result<std::uint32_t>::Ok(imageIndex);
}

// ── VulkanSwapchain::Present ────────────────────────────────────

auto VulkanSwapchain::Present(VkQueue presentQueue, VkSemaphore renderFinishedSemaphore)
    -> Result<void> {
    VkPresentInfoKHR presentInfo{};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = &renderFinishedSemaphore;

    VkSwapchainKHR swapchains[] = {swapchain_};
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = swapchains;
    presentInfo.pImageIndices = &currentImageIndex_;
    presentInfo.pResults = nullptr;

    const VkResult result = vkQueuePresentKHR(presentQueue, &presentInfo);

    const auto action = detail::ClassifySwapchainPresentResult(result);
    if (detail::RequestsSwapchainRecreation(action)) {
        needsRecreation_ = true;
    }
    if (detail::CanContinueSwapchainFrame(action)) {
        return Result<void>::Ok();
    }
    if (action == detail::SwapchainResultAction::StopFrameAndRequestRecreation) {
        return Result<void>::Err(ErrorCode::SwapchainOutOfDate,
                                 "Swapchain out of date during present",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (result != VK_SUCCESS) {
        return Result<void>::Err(MakeVkError("vkQueuePresentKHR", result));
    }

    return Result<void>::Ok();
}

// ── VulkanSwapchain::Frame Management ───────────────────────────

VulkanFrameData& VulkanSwapchain::GetCurrentFrame() {
    DUCT_ASSERT(!frames_.empty(), "Swapchain must own at least one frame slot");
    DUCT_ASSERT(frames_.size() == maxFramesInFlight_,
                "Per-frame resources must match the resolved frame-slot count");
    const auto frameCount = static_cast<std::uint32_t>(frames_.size());
    return frames_[currentFrame_ % frameCount];
}

const VulkanFrameData& VulkanSwapchain::GetCurrentFrame() const {
    DUCT_ASSERT(!frames_.empty(), "Swapchain must own at least one frame slot");
    DUCT_ASSERT(frames_.size() == maxFramesInFlight_,
                "Per-frame resources must match the resolved frame-slot count");
    const auto frameCount = static_cast<std::uint32_t>(frames_.size());
    return frames_[currentFrame_ % frameCount];
}

VulkanFrameData* VulkanSwapchain::GetFrame(std::uint32_t frameSlot) noexcept {
    if (frameSlot >= frames_.size()) {
        return nullptr;
    }
    return &frames_[frameSlot];
}

const VulkanFrameData* VulkanSwapchain::GetFrame(std::uint32_t frameSlot) const noexcept {
    if (frameSlot >= frames_.size()) {
        return nullptr;
    }
    return &frames_[frameSlot];
}

void VulkanSwapchain::AdvanceFrame() {
    DUCT_ASSERT(!frames_.empty(), "Swapchain must own at least one frame slot");
    DUCT_ASSERT(frames_.size() == maxFramesInFlight_,
                "Per-frame resources must match the resolved frame-slot count");
    const auto frameCount = static_cast<std::uint32_t>(frames_.size());
    currentFrame_ = (currentFrame_ + 1) % frameCount;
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
