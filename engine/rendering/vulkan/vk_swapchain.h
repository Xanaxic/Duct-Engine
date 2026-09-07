#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace duct::rhi::vulkan {

class VulkanSwapchainReplacementOutcome;

// Manages one Vulkan presentation target: swapchain images/views plus target-local acquire/present
// synchronization. Device command buffers and submission fences belong to VulkanFrameExecutor.
class VulkanSwapchain {
  public:
    VulkanSwapchain() noexcept = default;
    ~VulkanSwapchain();

    VulkanSwapchain(const VulkanSwapchain&) = delete;
    auto operator=(const VulkanSwapchain&) -> VulkanSwapchain& = delete;
    VulkanSwapchain(VulkanSwapchain&& other) noexcept;
    auto operator=(VulkanSwapchain&& other) noexcept -> VulkanSwapchain&;

    // Create the initial swapchain generation for the given surface.
    static auto Create(VkPhysicalDevice physicalDevice, VkDevice device, VkSurfaceKHR surface,
                       std::uint32_t graphicsQueueFamily, std::uint32_t presentQueueFamily,
                       std::uint32_t maxFramesInFlight, PresentMode preferredPresentMode,
                       std::uint32_t preferredWidth, std::uint32_t preferredHeight,
                       bool requireTransferSrc,
                       std::optional<std::uint32_t> frozenDeviceFrameSlotCount = std::nullopt,
                       bool transparentFramebuffer = false) -> Result<VulkanSwapchain>;

    // Create the next generation while preserving whether vkCreateSwapchainKHR retired this
    // generation. The caller owns active/retired generation installation and destruction.
    [[nodiscard]] auto CreateReplacement(std::uint32_t width, std::uint32_t height) const
        -> VulkanSwapchainReplacementOutcome;

    // Acquire one image while preserving the native status for the typed batch classifier.
    [[nodiscard]] auto AcquireNextImage(VkSemaphore imageAvailableSemaphore, VkFence fence,
                                        std::uint64_t timeoutNanoseconds) -> VkResult;

    // ── Accessors ─────────────────────────────────────────────────
    [[nodiscard]] VkSwapchainKHR Get() const noexcept { return swapchain_; }
    [[nodiscard]] VkFormat GetFormat() const noexcept { return format_; }
    [[nodiscard]] VkExtent2D GetExtent() const noexcept { return extent_; }
    [[nodiscard]] std::uint32_t GetImageCount() const noexcept {
        return static_cast<std::uint32_t>(images_.size());
    }
    [[nodiscard]] std::uint32_t GetCurrentImageIndex() const noexcept { return currentImageIndex_; }
    [[nodiscard]] VkImage GetCurrentImage() const noexcept {
        return currentImageIndex_ < images_.size() ? images_[currentImageIndex_] : VK_NULL_HANDLE;
    }
    [[nodiscard]] VkImageView GetCurrentImageView() const noexcept {
        return currentImageIndex_ < imageViews_.size() ? imageViews_[currentImageIndex_]
                                                       : VK_NULL_HANDLE;
    }
    [[nodiscard]] VkImageLayout GetCurrentImageLayout() const noexcept {
        return currentImageIndex_ < imageLayouts_.size() ? imageLayouts_[currentImageIndex_]
                                                         : VK_IMAGE_LAYOUT_UNDEFINED;
    }
    void SetCurrentImageLayout(VkImageLayout layout) noexcept {
        if (currentImageIndex_ < imageLayouts_.size()) {
            imageLayouts_[currentImageIndex_] = layout;
        }
    }
    [[nodiscard]] VkPresentModeKHR GetPresentMode() const noexcept { return presentMode_; }
    [[nodiscard]] bool IsValid() const noexcept { return swapchain_ != VK_NULL_HANDLE; }
    [[nodiscard]] bool NeedsRecreation() const noexcept { return needsRecreation_; }
    void RequestRecreation() noexcept { needsRecreation_ = true; }
    void ClearRecreationRequest() noexcept {
        needsRecreation_ = false;
        pendingWidth_ = 0;
        pendingHeight_ = 0;
    }

    [[nodiscard]] std::uint32_t GetFrameSyncSlotCount() const noexcept {
        return frameSyncSlotCount_;
    }
    // Target-local acquire semaphore indexed by the device-global frame slot.
    [[nodiscard]] VkSemaphore GetImageAvailableSemaphore(std::uint32_t frameSlot) const noexcept;
    // Per-image render finished semaphore for the currently acquired image.
    [[nodiscard]] VkSemaphore GetCurrentRenderFinishedSemaphore() const noexcept;

  private:
    VulkanSwapchain(VkSwapchainKHR swapchain, VkPhysicalDevice physicalDevice, VkDevice device,
                    VkSurfaceKHR surface, std::uint32_t graphicsQueueFamily,
                    std::uint32_t presentQueueFamily, VkFormat format, VkPresentModeKHR presentMode,
                    VkExtent2D extent, std::vector<VkImage> images,
                    std::vector<VkImageView> imageViews,
                    std::vector<VkSemaphore> imageAvailableSemaphores,
                    std::vector<VkSemaphore> renderFinishedSemaphores,
                    std::uint32_t frameSyncSlotCount, std::uint32_t requestedMaxFramesInFlight,
                    PresentMode preferredPresentMode, bool requireTransferSrc,
                    bool transparentFramebuffer);

    static auto CreateTracked(VkPhysicalDevice physicalDevice, VkDevice device,
                              VkSurfaceKHR surface, std::uint32_t graphicsQueueFamily,
                              std::uint32_t presentQueueFamily, std::uint32_t maxFramesInFlight,
                              PresentMode preferredPresentMode, std::uint32_t preferredWidth,
                              std::uint32_t preferredHeight, bool requireTransferSrc,
                              VkSwapchainKHR oldSwapchain,
                              std::optional<std::uint32_t> frozenDeviceFrameSlotCount,
                              bool& nativeCreateAttempted, bool transparentFramebuffer)
        -> Result<VulkanSwapchain>;

    void Destroy();

    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    std::uint32_t graphicsQueueFamily_ = 0;
    std::uint32_t presentQueueFamily_ = 0;
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkFormat format_ = VK_FORMAT_UNDEFINED;
    VkPresentModeKHR presentMode_ = VK_PRESENT_MODE_FIFO_KHR;
    PresentMode preferredPresentMode_ = PresentMode::Mailbox;
    bool requireTransferSrc_ = false;
    bool transparentFramebuffer_ = false;
    VkExtent2D extent_{};
    std::vector<VkImage> images_;
    std::vector<VkImageView> imageViews_;
    std::vector<VkImageLayout> imageLayouts_;
    std::vector<VkSemaphore>
        imageAvailableSemaphores_; // per device-global frame slot, target-owned
    std::vector<VkSemaphore> renderFinishedSemaphores_; // per-image, one per swapchain image
    std::uint32_t requestedMaxFramesInFlight_ = 2;
    std::uint32_t frameSyncSlotCount_ = 2;
    std::uint32_t currentImageIndex_ = 0;

    // Dirty flag: swapchain needs recreation due to resize/out-of-date/suboptimal status.
    bool needsRecreation_ = false;
    std::uint32_t pendingWidth_ = 0;
    std::uint32_t pendingHeight_ = 0;
};

enum class VulkanSwapchainReplacementDisposition : std::uint8_t {
    DeferredZeroExtent,
    Created,
    FailedBeforeOldRetirement,
    FailedAfterOldRetirement,
};

// Exactly one of replacement/error is present according to disposition. The factory-only
// construction keeps callers from inventing an impossible old-generation lifetime state.
class VulkanSwapchainReplacementOutcome {
  public:
    [[nodiscard]] static auto DeferredZeroExtent() -> VulkanSwapchainReplacementOutcome;
    [[nodiscard]] static auto Created(VulkanSwapchain replacement)
        -> VulkanSwapchainReplacementOutcome;
    [[nodiscard]] static auto FailedBeforeOldRetirement(Error error)
        -> VulkanSwapchainReplacementOutcome;
    [[nodiscard]] static auto FailedAfterOldRetirement(Error error)
        -> VulkanSwapchainReplacementOutcome;

    [[nodiscard]] auto GetDisposition() const noexcept -> VulkanSwapchainReplacementDisposition {
        return disposition_;
    }
    [[nodiscard]] auto HasReplacement() const noexcept -> bool { return replacement_.has_value(); }
    [[nodiscard]] auto HasError() const noexcept -> bool { return error_.has_value(); }
    [[nodiscard]] auto TakeReplacement() && -> VulkanSwapchain;
    [[nodiscard]] auto TakeError() && -> Error;

  private:
    VulkanSwapchainReplacementOutcome(VulkanSwapchainReplacementDisposition disposition,
                                      std::optional<VulkanSwapchain> replacement,
                                      std::optional<Error> error)
        : disposition_(disposition), replacement_(std::move(replacement)),
          error_(std::move(error)) {}

    VulkanSwapchainReplacementDisposition disposition_ =
        VulkanSwapchainReplacementDisposition::DeferredZeroExtent;
    std::optional<VulkanSwapchain> replacement_;
    std::optional<Error> error_;
};

} // namespace duct::rhi::vulkan
