#pragma once

#include "engine/core/error/result.h"

#include "win32_probe_support.h"

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct SDL_Window;

namespace duct::startup_handoff_probe {

enum class VulkanPresentDisposition : std::uint8_t {
    Presented,
    PresentedSuboptimal,
    NotPresentedOutOfDate,
};

struct VulkanPresentObservation {
    VulkanPresentDisposition disposition = VulkanPresentDisposition::NotPresentedOutOfDate;
    VkResult acquireResult = VK_SUCCESS;
    VkResult queuePresentResult = VK_SUCCESS;
    VkResult swapchainPresentResult = VK_SUCCESS;
    VkResult queueIdleResult = VK_SUCCESS;
    std::uint32_t imageIndex = 0;
    PixelExtent presentedExtent;
    std::uint64_t surfaceIdentity = 0;
    std::uint64_t swapchainIdentity = 0;
    std::uint64_t surfaceGeneration = 0;
};

struct VulkanEnvironmentSnapshot {
    std::string deviceName;
    std::string driverName;
    std::string driverInfo;
    std::vector<std::string> enabledInstanceExtensions;
    std::vector<std::string> enabledDeviceExtensions;
    std::vector<std::string> enabledLayers;
    std::uint32_t vendorId = 0;
    std::uint32_t deviceId = 0;
    std::uint32_t driverVersion = 0;
    std::uint32_t driverId = 0;
    std::uint32_t requestedApiVersion = 0;
    std::uint32_t deviceApiVersion = 0;
    std::uint32_t loaderApiVersion = 0;
    std::uint32_t headerApiVersion = 0;
    std::uint32_t graphicsQueueFamily = 0;
    std::uint32_t presentQueueFamily = 0;
    std::uint32_t imageCount = 0;
    std::uint32_t enabledCoreFeatureCount = 0;
    VkPhysicalDeviceType deviceType = VK_PHYSICAL_DEVICE_TYPE_OTHER;
    VkFormat surfaceFormat = VK_FORMAT_UNDEFINED;
    VkColorSpaceKHR colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    bool validationEnabled = false;
};

struct VulkanValidationMessage {
    VkDebugUtilsMessageSeverityFlagBitsEXT severity =
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT;
    VkDebugUtilsMessageTypeFlagsEXT type = 0;
    std::int32_t idNumber = 0;
    std::string idName;
    std::string message;
};

class VulkanHandoffProbe final {
  public:
    static auto Create(SDL_Window* window, PixelExtent requestedExtent, bool enableValidation)
        -> Result<VulkanHandoffProbe>;

    VulkanHandoffProbe(VulkanHandoffProbe&&) noexcept;
    auto operator=(VulkanHandoffProbe&&) noexcept -> VulkanHandoffProbe&;
    ~VulkanHandoffProbe();

    VulkanHandoffProbe(const VulkanHandoffProbe&) = delete;
    auto operator=(const VulkanHandoffProbe&) -> VulkanHandoffProbe& = delete;

    [[nodiscard]] auto PresentClearFrame(const std::array<float, 4>& color)
        -> Result<VulkanPresentObservation>;
    [[nodiscard]] auto Environment() const noexcept -> const VulkanEnvironmentSnapshot&;
    [[nodiscard]] auto Extent() const noexcept -> PixelExtent;
    [[nodiscard]] auto SurfaceIdentity() const noexcept -> std::uint64_t;
    [[nodiscard]] auto SwapchainIdentity() const noexcept -> std::uint64_t;
    [[nodiscard]] auto SurfaceGeneration() const noexcept -> std::uint64_t;
    [[nodiscard]] auto CopyValidationMessages() const -> std::vector<VulkanValidationMessage>;
    [[nodiscard]] auto ValidationErrorCount() const -> std::uint32_t;
    [[nodiscard]] auto ValidationWarningCount() const -> std::uint32_t;

  private:
    struct State;
    explicit VulkanHandoffProbe(std::unique_ptr<State> state);

    std::unique_ptr<State> state_;
};

[[nodiscard]] auto VulkanResultName(VkResult result) noexcept -> const char*;
[[nodiscard]] auto VulkanPresentDispositionName(VulkanPresentDisposition disposition) noexcept
    -> const char*;
[[nodiscard]] auto VulkanVersionText(std::uint32_t version) -> std::string;
[[nodiscard]] auto VulkanDeviceTypeName(VkPhysicalDeviceType type) noexcept -> const char*;
[[nodiscard]] auto VulkanPresentModeName(VkPresentModeKHR mode) noexcept -> const char*;
[[nodiscard]] auto
VulkanValidationSeverityName(VkDebugUtilsMessageSeverityFlagBitsEXT severity) noexcept -> const
    char*;

} // namespace duct::startup_handoff_probe
