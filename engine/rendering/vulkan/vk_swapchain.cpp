#include "vk_swapchain.h"
#include "vk_common.h"
#include "vk_frame.h"

#include "engine/core/log/log.h"

#include <algorithm>

namespace duct {
namespace rhi {
namespace vulkan {

namespace {

[[nodiscard]] auto ChooseSurfaceFormat(VkPhysicalDevice physicalDevice,
                                        VkSurfaceKHR surface)
    -> VkSurfaceFormatKHR {
    std::uint32_t formatCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &formatCount, nullptr);

    std::vector<VkSurfaceFormatKHR> formats(formatCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &formatCount, formats.data());

    // Prefer sRGB formats.
    for (const auto& fmt : formats) {
        if (fmt.format == VK_FORMAT_B8G8R8A8_SRGB &&
            fmt.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            return fmt;
        }
    }

    // Fallback: R8G8B8A8 sRGB
    for (const auto& fmt : formats) {
        if (fmt.format == VK_FORMAT_R8G8B8A8_SRGB &&
            fmt.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            return fmt;
        }
    }

    // Any format.
    return formats.empty() ? VkSurfaceFormatKHR{ VK_FORMAT_B8G8R8A8_UNORM,
                                                  VK_COLOR_SPACE_SRGB_NONLINEAR_KHR }
                           : formats[0];
}

[[nodiscard]] auto ToVkPresentMode(PresentMode mode) -> VkPresentModeKHR {
    switch (mode) {
        case PresentMode::Immediate:
            return VK_PRESENT_MODE_IMMEDIATE_KHR;
        case PresentMode::Mailbox:
            return VK_PRESENT_MODE_MAILBOX_KHR;
        case PresentMode::Fifo:
        default:
            return VK_PRESENT_MODE_FIFO_KHR;
    }
}

[[nodiscard]] auto ChoosePresentMode(VkPhysicalDevice physicalDevice,
                                      VkSurfaceKHR surface,
                                      PresentMode preferredMode) -> VkPresentModeKHR {
    std::uint32_t modeCount = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice, surface, &modeCount, nullptr);

    std::vector<VkPresentModeKHR> modes(modeCount);
    vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice, surface, &modeCount, modes.data());

    const VkPresentModeKHR requestedMode = ToVkPresentMode(preferredMode);
    if (std::find(modes.begin(), modes.end(), requestedMode) != modes.end()) {
        return requestedMode;
    }

    // FIFO is guaranteed by Vulkan and is the safest fallback.
    for (const auto mode : modes) {
        if (mode == VK_PRESENT_MODE_FIFO_KHR) {
            return mode;
        }
    }

    // Last resort: immediate.
    return VK_PRESENT_MODE_IMMEDIATE_KHR;
}

[[nodiscard]] auto ChooseExtent(VkPhysicalDevice physicalDevice,
                                 VkSurfaceKHR surface,
                                 std::uint32_t preferredWidth,
                                 std::uint32_t preferredHeight) -> VkExtent2D {
    VkSurfaceCapabilitiesKHR capabilities{};
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice, surface, &capabilities);

    if (capabilities.currentExtent.width != 0xFFFFFFFF) {
        // Surface extent is fixed (matches window size).
        return capabilities.currentExtent;
    }

    // Clamp to surface capabilities.
    VkExtent2D extent;
    extent.width = std::clamp(preferredWidth,
                              capabilities.minImageExtent.width,
                              capabilities.maxImageExtent.width);
    extent.height = std::clamp(preferredHeight,
                               capabilities.minImageExtent.height,
                               capabilities.maxImageExtent.height);
    return extent;
}

} // namespace

// ── VulkanSwapchain ─────────────────────────────────────────────

VulkanSwapchain::VulkanSwapchain(VkSwapchainKHR swapchain,
                                  VkPhysicalDevice physicalDevice,
                                  VkDevice device,
                                  VkSurfaceKHR surface,
                                  std::uint32_t graphicsQueueFamily,
                                  std::uint32_t presentQueueFamily,
                                  VkFormat format,
                                  VkPresentModeKHR presentMode,
                                  VkExtent2D extent,
                                  std::vector<VkImage> images,
                                   std::vector<VkImageView> imageViews,
                                   std::vector<VkSemaphore> renderFinishedSemaphores,
                                   std::unique_ptr<VulkanFrameData[]> frames,
                                  std::uint32_t maxFramesInFlight,
                                  PresentMode preferredPresentMode)
    : physicalDevice_(physicalDevice)
    , device_(device)
    , surface_(surface)
    , graphicsQueueFamily_(graphicsQueueFamily)
    , presentQueueFamily_(presentQueueFamily)
    , swapchain_(swapchain)
    , format_(format)
    , presentMode_(presentMode)
    , extent_(extent)
    , images_(std::move(images))
    , imageViews_(std::move(imageViews))
    , renderFinishedSemaphores_(std::move(renderFinishedSemaphores))
    , frames_(std::move(frames))
    , maxFramesInFlight_(maxFramesInFlight)
    , preferredPresentMode_(preferredPresentMode) {}

VulkanSwapchain::VulkanSwapchain(VulkanSwapchain&& other) noexcept
    : physicalDevice_(other.physicalDevice_)
    , device_(other.device_)
    , surface_(other.surface_)
    , graphicsQueueFamily_(other.graphicsQueueFamily_)
    , presentQueueFamily_(other.presentQueueFamily_)
    , swapchain_(other.swapchain_)
    , format_(other.format_)
    , presentMode_(other.presentMode_)
    , extent_(other.extent_)
    , images_(std::move(other.images_))
    , imageViews_(std::move(other.imageViews_))
    , renderFinishedSemaphores_(std::move(other.renderFinishedSemaphores_))
    , frames_(std::move(other.frames_))
    , maxFramesInFlight_(other.maxFramesInFlight_)
    , preferredPresentMode_(other.preferredPresentMode_)
    , currentFrame_(other.currentFrame_)
    , currentImageIndex_(other.currentImageIndex_)
    , needsRecreation_(other.needsRecreation_)
    , pendingWidth_(other.pendingWidth_)
    , pendingHeight_(other.pendingHeight_) {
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
        renderFinishedSemaphores_ = std::move(other.renderFinishedSemaphores_);
        frames_ = std::move(other.frames_);
        maxFramesInFlight_ = other.maxFramesInFlight_;
        preferredPresentMode_ = other.preferredPresentMode_;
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
    if (device_ == VK_NULL_HANDLE) return;

    if (frames_) {
        DestroyFrameData(device_, frames_.get(), maxFramesInFlight_);
        frames_.reset();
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

auto VulkanSwapchain::Create(VkPhysicalDevice physicalDevice,
                              VkDevice device,
                              VkSurfaceKHR surface,
                              std::uint32_t graphicsQueueFamily,
                              std::uint32_t presentQueueFamily,
                              std::uint32_t maxFramesInFlight,
                              PresentMode preferredPresentMode,
                              std::uint32_t preferredWidth,
                              std::uint32_t preferredHeight)
    -> Result<VulkanSwapchain> {

    // ── Surface queries ─────────────────────────────────────────
    const VkSurfaceFormatKHR surfaceFormat =
        ChooseSurfaceFormat(physicalDevice, surface);
    const VkPresentModeKHR presentMode =
        ChoosePresentMode(physicalDevice, surface, preferredPresentMode);
    const VkExtent2D extent =
        ChooseExtent(physicalDevice, surface, preferredWidth, preferredHeight);

    if (extent.width == 0 || extent.height == 0) {
        return Result<VulkanSwapchain>::Err(
            ErrorCode::SwapchainCreationFailed,
            "Swapchain extent is 0 (window minimized?)");
    }

    VkSurfaceCapabilitiesKHR capabilities{};
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice, surface, &capabilities);

    // Prefer triple buffering (3 images minimum).
    std::uint32_t imageCount = std::max(capabilities.minImageCount, 3u);
    if (capabilities.maxImageCount > 0) {
        imageCount = std::min(imageCount, capabilities.maxImageCount);
    }

    DUCT_LOG_INFO(log::Category{"Vulkan"},
        "Creating swapchain: %dx%d, format=%d, presentMode=%d, images=%u",
        extent.width, extent.height,
        static_cast<int>(surfaceFormat.format),
        static_cast<int>(presentMode),
        imageCount);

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

    std::uint32_t queueFamilyIndices[] = { graphicsQueueFamily, presentQueueFamily };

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
    createInfo.oldSwapchain = VK_NULL_HANDLE;

    // ── Create swapchain ────────────────────────────────────────
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    const VkResult result =
        vkCreateSwapchainKHR(device, &createInfo, nullptr, &swapchain);
    if (result != VK_SUCCESS) {
        return Result<VulkanSwapchain>::Err(
            ErrorCode::SwapchainCreationFailed,
            BuildVkErrorMessage("vkCreateSwapchainKHR", result));
    }

    // ── Get swapchain images ────────────────────────────────────
    std::uint32_t actualImageCount = 0;
    vkGetSwapchainImagesKHR(device, swapchain, &actualImageCount, nullptr);

    std::vector<VkImage> images(actualImageCount);
    vkGetSwapchainImagesKHR(device, swapchain, &actualImageCount, images.data());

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
        const VkResult viewResult =
            vkCreateImageView(device, &viewInfo, nullptr, &imageViews[i]);
        if (viewResult != VK_SUCCESS) {
            // Clean up already created views.
            for (std::uint32_t j = 0; j < i; ++j) {
                vkDestroyImageView(device, imageViews[j], nullptr);
            }
            vkDestroySwapchainKHR(device, swapchain, nullptr);
            return Result<VulkanSwapchain>::Err(
                ErrorCode::SwapchainCreationFailed,
                BuildVkErrorMessage("vkCreateImageView", viewResult));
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
                ErrorCode::SwapchainCreationFailed,
                BuildVkErrorMessage("vkCreateSemaphore(renderFinished per-image)", semResult));
        }
    }

    // ── Create per-frame resources ──────────────────────────────
    auto framesResult = CreateFrameData(device, graphicsQueueFamily, maxFramesInFlight);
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
            ErrorCode::SwapchainCreationFailed,
            std::string(framesResult.GetMessage()));
    }

    DUCT_LOG_INFO(log::Category{"Vulkan"},
        "Swapchain created: %u images, maxFramesInFlight=%u",
        actualImageCount, maxFramesInFlight);

    return Result<VulkanSwapchain>::Ok(
        VulkanSwapchain(swapchain, physicalDevice, device, surface,
                graphicsQueueFamily, presentQueueFamily,
                surfaceFormat.format, presentMode, extent, std::move(images),
                        std::move(imageViews),
                        std::move(renderFinishedSemaphores),
                        std::move(framesResult).Unwrap(),
                maxFramesInFlight, preferredPresentMode));
}

// ── VulkanSwapchain::Recreate ───────────────────────────────────

auto VulkanSwapchain::Recreate(std::uint32_t width, std::uint32_t height) -> Result<void> {
    if (width == 0 || height == 0) {
        // Minimized — defer recreation.
        needsRecreation_ = true;
        pendingWidth_ = width;
        pendingHeight_ = height;
        return Result<void>::Err(ErrorCode::SwapchainCreationFailed,
            "Cannot recreate swapchain with zero-sized framebuffer");
    }

    auto recreated = Create(physicalDevice_, device_, surface_, graphicsQueueFamily_,
        presentQueueFamily_, maxFramesInFlight_, preferredPresentMode_, width, height);
    if (recreated.IsErr()) {
        return Result<void>::Err(recreated.GetError(), std::string(recreated.GetMessage()));
    }

    *this = std::move(recreated).Unwrap();
    needsRecreation_ = false;
    pendingWidth_ = 0;
    pendingHeight_ = 0;

    return Result<void>::Ok();
}

// ── VulkanSwapchain::AcquireNextImage ───────────────────────────

auto VulkanSwapchain::AcquireNextImage(VkSemaphore imageAvailableSemaphore,
                                        VkFence fence) -> Result<std::uint32_t> {
    std::uint32_t imageIndex = 0;
    const VkResult result = vkAcquireNextImageKHR(
        device_, swapchain_, UINT64_MAX,
        imageAvailableSemaphore, fence,
        &imageIndex);

    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
        needsRecreation_ = true;
        if (result == VK_ERROR_OUT_OF_DATE_KHR) {
            return Result<std::uint32_t>::Err(
                ErrorCode::Unknown, "Swapchain out of date");
        }
    } else if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
        return Result<std::uint32_t>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkAcquireNextImageKHR", result));
    }

    currentImageIndex_ = imageIndex;
    return Result<std::uint32_t>::Ok(imageIndex);
}

// ── VulkanSwapchain::Present ────────────────────────────────────

auto VulkanSwapchain::Present(VkQueue presentQueue,
                               VkSemaphore renderFinishedSemaphore) -> Result<void> {
    VkPresentInfoKHR presentInfo{};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = &renderFinishedSemaphore;

    VkSwapchainKHR swapchains[] = { swapchain_ };
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = swapchains;
    presentInfo.pImageIndices = &currentImageIndex_;
    presentInfo.pResults = nullptr;

    const VkResult result = vkQueuePresentKHR(presentQueue, &presentInfo);

    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
        needsRecreation_ = true;
        if (result == VK_ERROR_OUT_OF_DATE_KHR) {
            return Result<void>::Err(
                ErrorCode::Unknown, "Swapchain out of date during present");
        }
    } else if (result != VK_SUCCESS) {
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkQueuePresentKHR", result));
    }

    return Result<void>::Ok();
}

// ── VulkanSwapchain::Frame Management ───────────────────────────

VulkanFrameData& VulkanSwapchain::GetCurrentFrame() {
    return frames_[currentFrame_ % maxFramesInFlight_];
}

const VulkanFrameData& VulkanSwapchain::GetCurrentFrame() const {
    return frames_[currentFrame_ % maxFramesInFlight_];
}

void VulkanSwapchain::AdvanceFrame() {
    currentFrame_ = (currentFrame_ + 1) % maxFramesInFlight_;
}

VkSemaphore VulkanSwapchain::GetCurrentRenderFinishedSemaphore() const noexcept {
    return currentImageIndex_ < renderFinishedSemaphores_.size()
               ? renderFinishedSemaphores_[currentImageIndex_]
               : VK_NULL_HANDLE;
}

} // namespace vulkan
} // namespace rhi
} // namespace duct
