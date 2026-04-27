#include "vk_device.h"

#include "vk_common.h"
#include "vk_instance.h"
#include "vk_physical_device.h"
#include "vk_swapchain.h"
#include "vk_frame.h"

#include "engine/core/log/log.h"
#include "engine/platform/vulkan_surface.h"
#include "engine/rendering/rhi/rhi_swapchain.h"

#include <vulkan/vulkan.h>

#include <set>
#include <string>

namespace duct {
namespace rhi {
namespace vulkan {

// ── Vulkan RHISwapchain wrapper (maps to VulkanSwapchain) ──────

class VulkanRHISwapchain final : public RHISwapchain {
public:
    explicit VulkanRHISwapchain(const VulkanSwapchain& swapchain)
        : swapchain_(&swapchain) {}

    [[nodiscard]] std::uint32_t GetImageCount() const noexcept override {
        return swapchain_->GetImageCount();
    }
    [[nodiscard]] std::uint32_t GetWidth() const noexcept override {
        return swapchain_->GetExtent().width;
    }
    [[nodiscard]] std::uint32_t GetHeight() const noexcept override {
        return swapchain_->GetExtent().height;
    }
    [[nodiscard]] Format GetFormat() const noexcept override {
        // Map Vulkan format to RHI format.
        switch (swapchain_->GetFormat()) {
            case VK_FORMAT_B8G8R8A8_UNORM:
                return Format::B8G8R8A8_UNorm;
            case VK_FORMAT_R8G8B8A8_UNORM:
                return Format::R8G8B8A8_UNorm;
            case VK_FORMAT_B8G8R8A8_SRGB:
                return Format::B8G8R8A8_SRGB;
            case VK_FORMAT_R8G8B8A8_SRGB:
                return Format::R8G8B8A8_SRGB;
            default:
                return Format::Undefined;
        }
    }
    [[nodiscard]] PresentMode GetPresentMode() const noexcept override {
        switch (swapchain_->GetPresentMode()) {
            case VK_PRESENT_MODE_MAILBOX_KHR:
                return PresentMode::Mailbox;
            case VK_PRESENT_MODE_IMMEDIATE_KHR:
                return PresentMode::Immediate;
            case VK_PRESENT_MODE_FIFO_KHR:
            default:
                return PresentMode::Fifo;
        }
    }

private:
    const VulkanSwapchain* swapchain_;
};

// ── VulkanDevice::Impl ──────────────────────────────────────────

struct VulkanDevice::Impl {
    ~Impl() { Destroy(); }

    void Destroy() noexcept {
        if (device != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(device);
        }

        rhiSwapchain.reset();
        swapchain.reset();

        if (device != VK_NULL_HANDLE) {
            vkDestroyDevice(device, nullptr);
            device = VK_NULL_HANDLE;
        }

        if (surface != VK_NULL_HANDLE && instance.Get() != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(instance.Get(), surface, nullptr);
            surface = VK_NULL_HANDLE;
        }
    }

    VulkanInstance instance;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue graphicsQueue = VK_NULL_HANDLE;
    VkQueue presentQueue = VK_NULL_HANDLE;
    std::uint32_t graphicsQueueFamily = 0;
    std::uint32_t presentQueueFamily = 0;
    VkSurfaceKHR surface = VK_NULL_HANDLE;

    std::unique_ptr<VulkanSwapchain> swapchain;
    std::unique_ptr<VulkanRHISwapchain> rhiSwapchain;

    bool framebufferResized = false;
    std::uint32_t pendingWidth = 0;
    std::uint32_t pendingHeight = 0;
    std::uint32_t maxFramesInFlight = 2;
};

// ── VulkanDevice ────────────────────────────────────────────────

VulkanDevice::VulkanDevice() noexcept = default;

VulkanDevice::VulkanDevice(VulkanDevice&& other) noexcept
    : impl_(std::move(other.impl_)) {}

auto VulkanDevice::operator=(VulkanDevice&& other) noexcept -> VulkanDevice& {
    if (this != &other) {
        impl_ = std::move(other.impl_);
    }
    return *this;
}

VulkanDevice::~VulkanDevice() = default;

// ── RHIDevice overrides ─────────────────────────────────────────

Backend VulkanDevice::GetBackend() const noexcept {
    return Backend::Vulkan;
}

// ── VulkanDevice::Create ────────────────────────────────────────

auto VulkanDevice::Create(const RHIConfig& config,
                          const platform::Window& window)
    -> Result<std::unique_ptr<VulkanDevice>> {

    auto impl = std::make_unique<Impl>();
    impl->maxFramesInFlight = config.maxFramesInFlight;

    // ── Get surface extensions from platform ────────────────────
    const auto surfaceExtensions =
        platform::GetRequiredVulkanInstanceExtensions(window);

    // ── Create Vulkan instance ─────────────────────────────────
    auto instanceResult = VulkanInstance::Create(
        "Duct Engine",
        config.enableValidation,
        config.enableDebugLabels,
        surfaceExtensions);

    if (instanceResult.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            instanceResult.GetError(),
            std::string(instanceResult.GetMessage()));
    }
    impl->instance = std::move(instanceResult).Unwrap();

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Vulkan instance created");

    // ── Create surface ──────────────────────────────────────────
    auto surfaceResult =
        platform::CreateVulkanSurface(impl->instance.Get(), window);
    if (surfaceResult.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            surfaceResult.GetError(),
            std::string(surfaceResult.GetMessage()));
    }
    impl->surface = surfaceResult.Unwrap();
    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Vulkan surface created");

    // ── Select physical device ──────────────────────────────────
    auto physicalDeviceResult =
        SelectPhysicalDevice(impl->instance.Get(), impl->surface);
    if (physicalDeviceResult.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            physicalDeviceResult.GetError(),
            std::string(physicalDeviceResult.GetMessage()));
    }
    const auto& physicalInfo = physicalDeviceResult.Unwrap();
    impl->physicalDevice = physicalInfo.device;
    impl->graphicsQueueFamily = physicalInfo.graphicsQueueFamily;
    impl->presentQueueFamily = physicalInfo.presentQueueFamily;

    DUCT_LOG_INFO(log::Category{"Vulkan"},
        "Physical device: '%s', graphicsQueue=%u, presentQueue=%u, dynamicRendering=%d",
        physicalInfo.properties.deviceName,
        impl->graphicsQueueFamily,
        impl->presentQueueFamily,
        physicalInfo.supportsDynamicRendering ? 1 : 0);

    // ── Create logical device ───────────────────────────────────
    // Use separate queue families if they differ.
    std::vector<VkDeviceQueueCreateInfo> queueCreateInfos;
    std::set<std::uint32_t> uniqueQueueFamilies = {
        impl->graphicsQueueFamily, impl->presentQueueFamily
    };

    const float queuePriority = 1.0f;
    for (std::uint32_t qFamily : uniqueQueueFamilies) {
        VkDeviceQueueCreateInfo queueInfo{};
        queueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queueInfo.queueFamilyIndex = qFamily;
        queueInfo.queueCount = 1;
        queueInfo.pQueuePriorities = &queuePriority;
        queueCreateInfos.push_back(queueInfo);
    }

    // Enable dynamic rendering (Vulkan 1.3 core feature).
    VkPhysicalDeviceDynamicRenderingFeatures dynamicRenderingFeature{};
    dynamicRenderingFeature.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES;
    dynamicRenderingFeature.dynamicRendering = VK_TRUE;

    // Enable synchronization2 (Vulkan 1.3 core, needed for dynamic rendering).
    VkPhysicalDeviceSynchronization2Features synchronization2Feature{};
    synchronization2Feature.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES;
    synchronization2Feature.synchronization2 = VK_TRUE;
    synchronization2Feature.pNext = &dynamicRenderingFeature;

    VkPhysicalDeviceFeatures deviceFeatures{};

    VkDeviceCreateInfo deviceCreateInfo{};
    deviceCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    deviceCreateInfo.pNext = &synchronization2Feature;
    deviceCreateInfo.queueCreateInfoCount =
        static_cast<std::uint32_t>(queueCreateInfos.size());
    deviceCreateInfo.pQueueCreateInfos = queueCreateInfos.data();
    deviceCreateInfo.pEnabledFeatures = &deviceFeatures;

    // Required device extensions.
    std::vector<const char*> deviceExtensions = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
    };

    deviceCreateInfo.enabledExtensionCount =
        static_cast<std::uint32_t>(deviceExtensions.size());
    deviceCreateInfo.ppEnabledExtensionNames = deviceExtensions.data();

    VkDevice logicalDevice = VK_NULL_HANDLE;
    const VkResult deviceResult =
        vkCreateDevice(impl->physicalDevice, &deviceCreateInfo, nullptr, &logicalDevice);
    if (deviceResult != VK_SUCCESS) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            ErrorCode::PipelineCreationFailed,
            BuildVkErrorMessage("vkCreateDevice", deviceResult));
    }
    impl->device = logicalDevice;

    // ── Get queues ──────────────────────────────────────────────
    vkGetDeviceQueue(impl->device, impl->graphicsQueueFamily, 0, &impl->graphicsQueue);
    vkGetDeviceQueue(impl->device, impl->presentQueueFamily, 0, &impl->presentQueue);

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Logical device created");

    // ── Get window framebuffer size ─────────────────────────────
    auto [fbWidth, fbHeight] = window.GetFramebufferSize();

    // ── Create swapchain ────────────────────────────────────────
    auto swapchainResult = VulkanSwapchain::Create(
        impl->physicalDevice,
        impl->device,
        impl->surface,
        impl->graphicsQueueFamily,
        impl->presentQueueFamily,
        impl->maxFramesInFlight,
        config.preferredPresentMode,
        fbWidth,
        fbHeight);

    if (swapchainResult.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            swapchainResult.GetError(),
            std::string(swapchainResult.GetMessage()));
    }

    impl->swapchain = std::make_unique<VulkanSwapchain>(
        std::move(swapchainResult).Unwrap());
    impl->rhiSwapchain = std::make_unique<VulkanRHISwapchain>(*impl->swapchain);

    // ── Build the device ────────────────────────────────────────
    auto device = std::unique_ptr<VulkanDevice>(new VulkanDevice());
    device->impl_ = std::move(impl);

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "VulkanDevice initialized successfully");
    return Result<std::unique_ptr<VulkanDevice>>::Ok(std::move(device));
}

// ── BeginFrame ──────────────────────────────────────────────────

auto VulkanDevice::BeginFrame() -> Result<void> {
    if (!impl_ || !impl_->swapchain) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }

    auto& swapchain = *impl_->swapchain;

    // Handle pending resize.
    if (impl_->framebufferResized) {
        impl_->framebufferResized = false;
        const std::uint32_t newWidth = impl_->pendingWidth;
        const std::uint32_t newHeight = impl_->pendingHeight;

        DUCT_LOG_INFO(log::Category{"Vulkan"},
            "Recreating swapchain: %ux%u", newWidth, newHeight);

        // Wait for device to be idle before destroying old swapchain.
        vkDeviceWaitIdle(impl_->device);

        auto recreateResult = swapchain.Recreate(newWidth, newHeight);
        if (recreateResult.IsErr()) {
            return recreateResult;
        }
    }

    // Wait for current frame fence (prevents CPU from getting too far ahead of GPU).
    auto& frameData = swapchain.GetCurrentFrame();
    vkWaitForFences(impl_->device, 1, &frameData.inFlightFence, VK_TRUE, UINT64_MAX);

    // Acquire next image.
    auto acquireResult =
        swapchain.AcquireNextImage(frameData.imageAvailableSemaphore, VK_NULL_HANDLE);

    if (acquireResult.IsErr()) {
        // Swapchain out of date — flag for recreation next frame.
        impl_->framebufferResized = true;
        impl_->pendingWidth = swapchain.GetExtent().width;
        impl_->pendingHeight = swapchain.GetExtent().height;
        return Result<void>::Err(acquireResult.GetError(),
                                 std::string(acquireResult.GetMessage()));
    }

    // Reset only after acquire succeeds. If acquire reports out-of-date, the previous
    // signaled fence must remain signaled so the next frame cannot deadlock.
    vkResetFences(impl_->device, 1, &frameData.inFlightFence);

    return Result<void>::Ok();
}

// ── ClearAndPresent ─────────────────────────────────────────────

auto VulkanDevice::ClearAndPresent(const ClearColor& color) -> Result<void> {
    if (!impl_ || !impl_->swapchain) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }

    auto& swapchain = *impl_->swapchain;
    auto& frameData = swapchain.GetCurrentFrame();

    // Reset command pool.
    DUCT_VK_CHECK(vkResetCommandPool(impl_->device, frameData.commandPool, 0));

    // Begin command buffer.
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    DUCT_VK_CHECK(vkBeginCommandBuffer(frameData.commandBuffer, &beginInfo));

    // Transition image from UNDEFINED to COLOR_ATTACHMENT_OPTIMAL.
    {
        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = swapchain.GetCurrentImage();
        barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        barrier.subresourceRange.baseMipLevel = 0;
        barrier.subresourceRange.levelCount = 1;
        barrier.subresourceRange.baseArrayLayer = 0;
        barrier.subresourceRange.layerCount = 1;
        barrier.srcAccessMask = 0;
        barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

        vkCmdPipelineBarrier(
            frameData.commandBuffer,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            0,
            0, nullptr,
            0, nullptr,
            1, &barrier);
    }

    // Dynamic rendering: clear color.
    {
        VkClearValue clearValue{};
        clearValue.color = {{color.r, color.g, color.b, color.a}};

        VkRenderingAttachmentInfo colorAttachment{};
        colorAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        colorAttachment.imageView = swapchain.GetCurrentImageView();
        colorAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        colorAttachment.clearValue = clearValue;

        VkRenderingInfo renderingInfo{};
        renderingInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        renderingInfo.renderArea = {
            {0, 0},
            swapchain.GetExtent()
        };
        renderingInfo.layerCount = 1;
        renderingInfo.colorAttachmentCount = 1;
        renderingInfo.pColorAttachments = &colorAttachment;

        vkCmdBeginRendering(frameData.commandBuffer, &renderingInfo);
        vkCmdEndRendering(frameData.commandBuffer);
    }

    // Transition image from COLOR_ATTACHMENT_OPTIMAL to PRESENT_SRC_KHR.
    {
        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = swapchain.GetCurrentImage();
        barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        barrier.subresourceRange.baseMipLevel = 0;
        barrier.subresourceRange.levelCount = 1;
        barrier.subresourceRange.baseArrayLayer = 0;
        barrier.subresourceRange.layerCount = 1;
        barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        barrier.dstAccessMask = 0;

        vkCmdPipelineBarrier(
            frameData.commandBuffer,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
            0,
            0, nullptr,
            0, nullptr,
            1, &barrier);
    }

    DUCT_VK_CHECK(vkEndCommandBuffer(frameData.commandBuffer));

    // Submit command buffer.
    VkPipelineStageFlags waitStages[] = {
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
    };

    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = &frameData.imageAvailableSemaphore;
    submitInfo.pWaitDstStageMask = waitStages;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &frameData.commandBuffer;
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = &frameData.renderFinishedSemaphore;

    const VkResult submitResult =
        vkQueueSubmit(impl_->graphicsQueue, 1, &submitInfo, frameData.inFlightFence);
    if (submitResult != VK_SUCCESS) {
        return Result<void>::Err(
            VkResultToErrorCode(submitResult),
            BuildVkErrorMessage("vkQueueSubmit", submitResult));
    }

    // Present.
    auto presentResult =
        swapchain.Present(impl_->presentQueue, frameData.renderFinishedSemaphore);
    if (presentResult.IsErr()) {
        impl_->framebufferResized = true;
        impl_->pendingWidth = swapchain.GetExtent().width;
        impl_->pendingHeight = swapchain.GetExtent().height;
        return presentResult;
    }

    // Advance to the next frame slot.
    swapchain.AdvanceFrame();

    return Result<void>::Ok();
}

// ── WaitIdle ────────────────────────────────────────────────────

void VulkanDevice::WaitIdle() noexcept {
    if (impl_ && impl_->device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(impl_->device);
    }
}

// ── OnFramebufferResize ─────────────────────────────────────────

void VulkanDevice::OnFramebufferResize(std::uint32_t width, std::uint32_t height) {
    if (!impl_) return;

    impl_->framebufferResized = true;
    impl_->pendingWidth = width;
    impl_->pendingHeight = height;
}

// ── GetSwapchain ────────────────────────────────────────────────

const RHISwapchain* VulkanDevice::GetSwapchain() const noexcept {
    return impl_ ? impl_->rhiSwapchain.get() : nullptr;
}

// ── Vulkan-specific accessors ───────────────────────────────────

VkDevice VulkanDevice::GetVkDevice() const noexcept {
    return impl_ ? impl_->device : VK_NULL_HANDLE;
}

VkPhysicalDevice VulkanDevice::GetVkPhysicalDevice() const noexcept {
    return impl_ ? impl_->physicalDevice : VK_NULL_HANDLE;
}

VkInstance VulkanDevice::GetVkInstance() const noexcept {
    return impl_ ? impl_->instance.Get() : VK_NULL_HANDLE;
}

std::uint32_t VulkanDevice::GetGraphicsQueueFamily() const noexcept {
    return impl_ ? impl_->graphicsQueueFamily : 0;
}

} // namespace vulkan
} // namespace rhi
} // namespace duct

// ── Factory function (in RHI namespace) ─────────────────────────

namespace duct {
namespace rhi {

auto CreateRHIDevice(const RHIConfig& config,
                     const platform::Window& window)
    -> Result<std::unique_ptr<RHIDevice>> {

    auto vulkanDevice = vulkan::VulkanDevice::Create(config, window);
    if (vulkanDevice.IsErr()) {
        return Result<std::unique_ptr<RHIDevice>>::Err(
            vulkanDevice.GetError(),
            std::string(vulkanDevice.GetMessage()));
    }

    return Result<std::unique_ptr<RHIDevice>>::Ok(
        std::move(vulkanDevice).Unwrap());
}

} // namespace rhi
} // namespace duct
