#include "vk_device.h"

#include "vk_buffer.h"
#include "vk_command_list.h"
#include "vk_common.h"
#include "vk_frame.h"
#include "vk_instance.h"
#include "vk_physical_device.h"
#include "vk_pipeline.h"
#include "vk_shader.h"
#include "vk_swapchain.h"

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
    explicit VulkanRHISwapchain(const VulkanSwapchain& swapchain) : swapchain_(&swapchain) {}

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
        if (device_ != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(device_);
        }

        // 1. Destroy pipelines BEFORE pipeline layouts
        for (auto& entry : pipelines_) {
            entry.pipeline = VulkanGraphicsPipeline{};
        }
        pipelines_.clear();
        freePipelineIndices_.clear();

        // 2. Destroy pipeline layouts BEFORE shaders
        for (auto& entry : pipelineLayouts_) {
            entry.layout = VulkanPipelineLayout{};
        }
        pipelineLayouts_.clear();
        freePipelineLayoutIndices_.clear();

        // 3. Destroy shaders
        for (auto& entry : shaders_) {
            entry.shader = VulkanShaderModule{};
        }
        shaders_.clear();
        freeShaderIndices_.clear();

        // 4. Destroy buffers
        for (auto& entry : buffers_) {
            entry.buffer = VulkanBuffer{}; // triggers Destroy → vkDestroyBuffer + vkFreeMemory
        }
        buffers_.clear();
        freeBufferIndices_.clear();

        // 5. Destroy transient resources (pool + fence for CopyBuffer)
        DestroyTransientResources();

        // 6. Destroy swapchain
        rhiSwapchain_.reset();
        swapchain_.reset();

        // 7. Destroy device
        if (device_ != VK_NULL_HANDLE) {
            vkDestroyDevice(device_, nullptr);
            device_ = VK_NULL_HANDLE;
        }

        // 8. Destroy surface
        if (surface_ != VK_NULL_HANDLE && instance_.Get() != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(instance_.Get(), surface_, nullptr);
            surface_ = VK_NULL_HANDLE;
        }
    }

    VulkanInstance instance_;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    VkQueue presentQueue_ = VK_NULL_HANDLE;
    std::uint32_t graphicsQueueFamily_ = 0;
    std::uint32_t presentQueueFamily_ = 0;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;

    std::unique_ptr<VulkanSwapchain> swapchain_;
    std::unique_ptr<VulkanRHISwapchain> rhiSwapchain_;

    // Buffer registry — maps Handle index → VulkanBuffer + generation
    struct BufferEntry {
        VulkanBuffer buffer;
        std::uint32_t generation = 0;
        BufferDesc desc;
    };
    std::vector<BufferEntry> buffers_;
    std::vector<std::uint32_t> freeBufferIndices_;

    // Shader registry
    struct ShaderEntry {
        VulkanShaderModule shader;
        std::uint32_t generation = 0;
    };
    std::vector<ShaderEntry> shaders_;
    std::vector<std::uint32_t> freeShaderIndices_;

    // Pipeline layout registry
    struct PipelineLayoutEntry {
        VulkanPipelineLayout layout;
        std::uint32_t generation = 0;
    };
    std::vector<PipelineLayoutEntry> pipelineLayouts_;
    std::vector<std::uint32_t> freePipelineLayoutIndices_;

    // Graphics pipeline registry
    struct PipelineEntry {
        VulkanGraphicsPipeline pipeline;
        std::uint32_t generation = 0;
    };
    std::vector<PipelineEntry> pipelines_;
    std::vector<std::uint32_t> freePipelineIndices_;

    bool framebufferResized_ = false;
    std::uint32_t pendingWidth_ = 0;
    std::uint32_t pendingHeight_ = 0;
    std::uint32_t maxFramesInFlight_ = 2;

    std::unique_ptr<VulkanCommandList> currentCommandList_;

    // Persistent transient resources for immediate copy operations (v0).
    VkCommandPool transientCommandPool_ = VK_NULL_HANDLE;
    VkFence transientFence_ = VK_NULL_HANDLE;

    auto EnsureTransientResources() -> Result<void> {
        if (transientCommandPool_ != VK_NULL_HANDLE && transientFence_ != VK_NULL_HANDLE) {
            return Result<void>::Ok();
        }
        DestroyTransientResources();

        VkCommandPoolCreateInfo poolInfo{};
        poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        poolInfo.queueFamilyIndex = graphicsQueueFamily_;
        poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        VkResult result = vkCreateCommandPool(device_, &poolInfo, nullptr, &transientCommandPool_);
        if (result != VK_SUCCESS) {
            transientCommandPool_ = VK_NULL_HANDLE;
            return Result<void>::Err(VkResultToErrorCode(result),
                                     BuildVkErrorMessage("vkCreateCommandPool", result));
        }

        VkFenceCreateInfo fenceInfo{};
        fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        result = vkCreateFence(device_, &fenceInfo, nullptr, &transientFence_);
        if (result != VK_SUCCESS) {
            DestroyTransientResources();
            return Result<void>::Err(VkResultToErrorCode(result),
                                     BuildVkErrorMessage("vkCreateFence", result));
        }

        return Result<void>::Ok();
    }

    void DestroyTransientResources() noexcept {
        if (transientFence_ != VK_NULL_HANDLE) {
            vkDestroyFence(device_, transientFence_, nullptr);
            transientFence_ = VK_NULL_HANDLE;
        }
        if (transientCommandPool_ != VK_NULL_HANDLE) {
            vkDestroyCommandPool(device_, transientCommandPool_, nullptr);
            transientCommandPool_ = VK_NULL_HANDLE;
        }
    }
};

// ── VulkanDevice ────────────────────────────────────────────────

VulkanDevice::VulkanDevice() noexcept = default;

VulkanDevice::VulkanDevice(VulkanDevice&& other) noexcept : impl_(std::move(other.impl_)) {}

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

auto VulkanDevice::Create(const RHIConfig& config, const platform::Window& window)
    -> Result<std::unique_ptr<VulkanDevice>> {

    auto impl = std::make_unique<Impl>();
    impl->maxFramesInFlight_ = config.maxFramesInFlight;

    // ── Get surface extensions from platform ────────────────────
    const auto surfaceExtensions = platform::GetRequiredVulkanInstanceExtensions(window);

    // ── Create Vulkan instance ─────────────────────────────────
    auto instanceResult = VulkanInstance::Create("Duct Engine", config.enableValidation,
                                                 config.enableDebugLabels, surfaceExtensions);

    if (instanceResult.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(instanceResult.GetError(),
                                                          std::string(instanceResult.GetMessage()));
    }
    impl->instance_ = std::move(instanceResult).Unwrap();

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Vulkan instance created");

    // ── Create surface ──────────────────────────────────────────
    auto surfaceResult = platform::CreateVulkanSurface(impl->instance_.Get(), window);
    if (surfaceResult.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(surfaceResult.GetError(),
                                                          std::string(surfaceResult.GetMessage()));
    }
    impl->surface_ = surfaceResult.Unwrap();
    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Vulkan surface created");

    // ── Select physical device ──────────────────────────────────
    auto physicalDeviceResult = SelectPhysicalDevice(impl->instance_.Get(), impl->surface_);
    if (physicalDeviceResult.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            physicalDeviceResult.GetError(), std::string(physicalDeviceResult.GetMessage()));
    }
    const auto& physicalInfo = physicalDeviceResult.Unwrap();
    impl->physicalDevice_ = physicalInfo.device;
    impl->graphicsQueueFamily_ = physicalInfo.graphicsQueueFamily;
    impl->presentQueueFamily_ = physicalInfo.presentQueueFamily;

    DUCT_LOG_INFO(log::Category{"Vulkan"},
                  "Physical device: '%s', graphicsQueue=%u, presentQueue=%u, dynamicRendering=%d",
                  physicalInfo.properties.deviceName, impl->graphicsQueueFamily_,
                  impl->presentQueueFamily_, physicalInfo.supportsDynamicRendering ? 1 : 0);

    // ── Create logical device ───────────────────────────────────
    // Use separate queue families if they differ.
    std::vector<VkDeviceQueueCreateInfo> queueCreateInfos;
    std::set<std::uint32_t> uniqueQueueFamilies = {impl->graphicsQueueFamily_,
                                                   impl->presentQueueFamily_};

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
    dynamicRenderingFeature.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES;
    dynamicRenderingFeature.dynamicRendering = VK_TRUE;

    // Enable synchronization2 (Vulkan 1.3 core, needed for dynamic rendering).
    VkPhysicalDeviceSynchronization2Features synchronization2Feature{};
    synchronization2Feature.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES;
    synchronization2Feature.synchronization2 = VK_TRUE;
    synchronization2Feature.pNext = &dynamicRenderingFeature;

    VkPhysicalDeviceFeatures deviceFeatures{};

    VkDeviceCreateInfo deviceCreateInfo{};
    deviceCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    deviceCreateInfo.pNext = &synchronization2Feature;
    deviceCreateInfo.queueCreateInfoCount = static_cast<std::uint32_t>(queueCreateInfos.size());
    deviceCreateInfo.pQueueCreateInfos = queueCreateInfos.data();
    deviceCreateInfo.pEnabledFeatures = &deviceFeatures;

    // Required device extensions.
    std::vector<const char*> deviceExtensions = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
    };

    deviceCreateInfo.enabledExtensionCount = static_cast<std::uint32_t>(deviceExtensions.size());
    deviceCreateInfo.ppEnabledExtensionNames = deviceExtensions.data();

    VkDevice logicalDevice = VK_NULL_HANDLE;
    const VkResult deviceResult =
        vkCreateDevice(impl->physicalDevice_, &deviceCreateInfo, nullptr, &logicalDevice);
    if (deviceResult != VK_SUCCESS) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            ErrorCode::PipelineCreationFailed, BuildVkErrorMessage("vkCreateDevice", deviceResult));
    }
    impl->device_ = logicalDevice;

    // ── Get queues ──────────────────────────────────────────────
    vkGetDeviceQueue(impl->device_, impl->graphicsQueueFamily_, 0, &impl->graphicsQueue_);
    vkGetDeviceQueue(impl->device_, impl->presentQueueFamily_, 0, &impl->presentQueue_);

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Logical device created");

    // ── Get window framebuffer size ─────────────────────────────
    auto framebufferSize = window.GetFramebufferSize();
    if (framebufferSize.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            framebufferSize.GetError(), std::string(framebufferSize.GetMessage()));
    }
    auto [fbWidth, fbHeight] = framebufferSize.Unwrap();

    // ── Create swapchain ────────────────────────────────────────
    auto swapchainResult = VulkanSwapchain::Create(
        impl->physicalDevice_, impl->device_, impl->surface_, impl->graphicsQueueFamily_,
        impl->presentQueueFamily_, impl->maxFramesInFlight_, config.preferredPresentMode, fbWidth,
        fbHeight);

    if (swapchainResult.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            swapchainResult.GetError(), std::string(swapchainResult.GetMessage()));
    }

    impl->swapchain_ = std::make_unique<VulkanSwapchain>(std::move(swapchainResult).Unwrap());
    impl->rhiSwapchain_ = std::make_unique<VulkanRHISwapchain>(*impl->swapchain_);

    // ── Build the device ────────────────────────────────────────
    auto device = std::make_unique<VulkanDevice>();
    device->impl_ = std::move(impl);

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "VulkanDevice initialized successfully");
    return Result<std::unique_ptr<VulkanDevice>>::Ok(std::move(device));
}

// ── BeginFrame ──────────────────────────────────────────────────

auto VulkanDevice::BeginFrame() -> Result<void> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }

    auto& swapchain = *impl_->swapchain_;

    // Handle pending resize.
    if (impl_->framebufferResized_) {
        impl_->framebufferResized_ = false;
        const std::uint32_t newWidth = impl_->pendingWidth_;
        const std::uint32_t newHeight = impl_->pendingHeight_;

        DUCT_LOG_INFO(log::Category{"Vulkan"}, "Recreating swapchain: %ux%u", newWidth, newHeight);

        // Wait for device to be idle before destroying old swapchain.
        vkDeviceWaitIdle(impl_->device_);

        auto recreateResult = swapchain.Recreate(newWidth, newHeight);
        if (recreateResult.IsErr()) {
            return recreateResult;
        }
    }

    // Wait for current frame fence (prevents CPU from getting too far ahead of GPU).
    auto& frameData = swapchain.GetCurrentFrame();
    vkWaitForFences(impl_->device_, 1, &frameData.inFlightFence, VK_TRUE, UINT64_MAX);

    // Acquire next image.
    auto acquireResult =
        swapchain.AcquireNextImage(frameData.imageAvailableSemaphore, VK_NULL_HANDLE);

    if (acquireResult.IsErr()) {
        // Swapchain out of date — flag for recreation next frame.
        impl_->framebufferResized_ = true;
        impl_->pendingWidth_ = swapchain.GetExtent().width;
        impl_->pendingHeight_ = swapchain.GetExtent().height;
        return Result<void>::Err(acquireResult.GetError(), std::string(acquireResult.GetMessage()));
    }

    // Reset only after acquire succeeds. If acquire reports out-of-date, the previous
    // signaled fence must remain signaled so the next frame cannot deadlock.
    vkResetFences(impl_->device_, 1, &frameData.inFlightFence);

    return Result<void>::Ok();
}

// ── AbortFrame ──────────────────────────────────────────────────

auto VulkanDevice::AbortFrame() noexcept -> void {
    if (!impl_ || !impl_->swapchain_) return;

    auto& frameData = impl_->swapchain_->GetCurrentFrame();
    VkSemaphore renderFinishedSem = impl_->swapchain_->GetCurrentRenderFinishedSemaphore();

    VkCommandBuffer cmdBuf = VK_NULL_HANDLE;
    VkResult result = VK_SUCCESS;

    auto transientResult = impl_->EnsureTransientResources();
    if (transientResult.IsErr()) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"}, "AbortFrame transient setup failed: %.*s",
                       static_cast<int>(transientResult.GetMessage().size()),
                       transientResult.GetMessage().data());
        result = VK_ERROR_INITIALIZATION_FAILED;
    } else {
        VkCommandBufferAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocInfo.commandPool = impl_->transientCommandPool_;
        allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocInfo.commandBufferCount = 1;

        result = vkAllocateCommandBuffers(impl_->device_, &allocInfo, &cmdBuf);
    }

    if (result == VK_SUCCESS) {
        VkCommandBufferBeginInfo beginInfo{};
        beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

        result = vkBeginCommandBuffer(cmdBuf, &beginInfo);
        if (result == VK_SUCCESS) {
            VkImageMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = impl_->swapchain_->GetCurrentImage();
            barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            barrier.subresourceRange.baseMipLevel = 0;
            barrier.subresourceRange.levelCount = 1;
            barrier.subresourceRange.baseArrayLayer = 0;
            barrier.subresourceRange.layerCount = 1;
            barrier.srcAccessMask = 0;
            barrier.dstAccessMask = 0;

            vkCmdPipelineBarrier(cmdBuf, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                 VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0,
                                 nullptr, 1, &barrier);

            result = vkEndCommandBuffer(cmdBuf);
        }
    }

    if (result != VK_SUCCESS) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"},
                       "AbortFrame failed to record present transition: %s",
                       BuildVkErrorMessage("AbortFrame", result).c_str());
    }

    VkPipelineStageFlags waitStages[] = {VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT};

    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = &frameData.imageAvailableSemaphore;
    submitInfo.pWaitDstStageMask = waitStages;
    submitInfo.commandBufferCount = result == VK_SUCCESS ? 1u : 0u;
    submitInfo.pCommandBuffers = result == VK_SUCCESS ? &cmdBuf : nullptr;
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = &renderFinishedSem;

    const VkResult submitResult =
        vkQueueSubmit(impl_->graphicsQueue_, 1, &submitInfo, frameData.inFlightFence);
    if (submitResult != VK_SUCCESS) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"}, "AbortFrame submit failed: %s",
                       BuildVkErrorMessage("vkQueueSubmit", submitResult).c_str());
        if (cmdBuf != VK_NULL_HANDLE) {
            vkFreeCommandBuffers(impl_->device_, impl_->transientCommandPool_, 1, &cmdBuf);
        }
        return;
    }

    auto presentResult = impl_->swapchain_->Present(impl_->presentQueue_, renderFinishedSem);
    if (presentResult.IsErr()) {
        impl_->framebufferResized_ = true;
        impl_->pendingWidth_ = impl_->swapchain_->GetExtent().width;
        impl_->pendingHeight_ = impl_->swapchain_->GetExtent().height;
        DUCT_LOG_WARN(log::Category{"Vulkan"}, "AbortFrame present failed: %.*s",
                      static_cast<int>(presentResult.GetMessage().size()),
                      presentResult.GetMessage().data());
    }

    vkWaitForFences(impl_->device_, 1, &frameData.inFlightFence, VK_TRUE, UINT64_MAX);

    if (cmdBuf != VK_NULL_HANDLE) {
        vkFreeCommandBuffers(impl_->device_, impl_->transientCommandPool_, 1, &cmdBuf);
    }

    impl_->currentCommandList_.reset();
    impl_->swapchain_->AdvanceFrame();
}

// ── ClearAndPresent ─────────────────────────────────────────────

auto VulkanDevice::ClearAndPresent(const ClearColor& color) -> Result<void> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }

    auto cmdListResult = BeginCommandList();
    if (cmdListResult.IsErr()) {
        AbortFrame();
        return Result<void>::Err(cmdListResult.GetError(), std::string(cmdListResult.GetMessage()));
    }
    auto* cmdList = cmdListResult.Unwrap();

    // Begin recording.
    auto beginResult = cmdList->Begin();
    if (beginResult.IsErr()) {
        AbortFrame();
        return beginResult;
    }

    // Begin rendering (handles UNDEFINED→COLOR_ATTACHMENT barrier internally).
    RenderingInfo renderingInfo{};
    renderingInfo.colorAttachment.clearColor = color;
    renderingInfo.renderWidth = impl_->swapchain_->GetExtent().width;
    renderingInfo.renderHeight = impl_->swapchain_->GetExtent().height;

    auto renderResult = cmdList->BeginRendering(renderingInfo);
    if (renderResult.IsErr()) {
        AbortFrame();
        return renderResult;
    }

    auto endRenderResult = cmdList->EndRendering();
    if (endRenderResult.IsErr()) {
        AbortFrame();
        return endRenderResult;
    }

    // End recording.
    auto endResult = cmdList->End();
    if (endResult.IsErr()) {
        AbortFrame();
        return endResult;
    }

    return SubmitAndPresent(*cmdList);
}

// ── SubmitAndPresent ────────────────────────────────────────────

auto VulkanDevice::SubmitAndPresent(RHICommandList& cmdList) -> Result<void> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }

    // Verify the command list is the one created by BeginCommandList for the current frame.
    if (!impl_->currentCommandList_ || &cmdList != impl_->currentCommandList_.get()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SubmitAndPresent: command list not from this device/frame");
    }

    auto* vkCmdList = impl_->currentCommandList_.get();

    // Submit command buffer.
    auto& frameData = impl_->swapchain_->GetCurrentFrame();

    VkPipelineStageFlags waitStages[] = {VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT};

    VkSemaphore renderFinishedSem = impl_->swapchain_->GetCurrentRenderFinishedSemaphore();

    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = &frameData.imageAvailableSemaphore;
    submitInfo.pWaitDstStageMask = waitStages;
    submitInfo.commandBufferCount = 1;
    VkCommandBuffer cmdBuf = vkCmdList->GetVkCommandBuffer();
    submitInfo.pCommandBuffers = &cmdBuf;
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = &renderFinishedSem;

    const VkResult submitResult =
        vkQueueSubmit(impl_->graphicsQueue_, 1, &submitInfo, frameData.inFlightFence);
    if (submitResult != VK_SUCCESS) {
        return Result<void>::Err(VkResultToErrorCode(submitResult),
                                 BuildVkErrorMessage("vkQueueSubmit", submitResult));
    }

    // Present.
    auto presentResult = impl_->swapchain_->Present(impl_->presentQueue_, renderFinishedSem);
    if (presentResult.IsErr()) {
        impl_->framebufferResized_ = true;
        impl_->pendingWidth_ = impl_->swapchain_->GetExtent().width;
        impl_->pendingHeight_ = impl_->swapchain_->GetExtent().height;
        return presentResult;
    }

    // Advance to the next frame slot.
    impl_->swapchain_->AdvanceFrame();

    return Result<void>::Ok();
}

// ── WaitIdle ────────────────────────────────────────────────────

void VulkanDevice::WaitIdle() noexcept {
    if (impl_ && impl_->device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(impl_->device_);
    }
}

// ── OnFramebufferResize ─────────────────────────────────────────

void VulkanDevice::OnFramebufferResize(std::uint32_t width, std::uint32_t height) {
    if (!impl_)
        return;

    impl_->framebufferResized_ = true;
    impl_->pendingWidth_ = width;
    impl_->pendingHeight_ = height;
}

// ── GetSwapchain ────────────────────────────────────────────────

auto VulkanDevice::GetSwapchain() const -> Result<std::reference_wrapper<const RHISwapchain>> {
    if (!impl_ || !impl_->rhiSwapchain_) {
        return Result<std::reference_wrapper<const RHISwapchain>>::Err(
            ErrorCode::Unknown, "Swapchain not available");
    }
    return Result<std::reference_wrapper<const RHISwapchain>>::Ok(std::cref(*impl_->rhiSwapchain_));
}

// ── BeginCommandList ──────────────────────────────────────────────

auto VulkanDevice::BeginCommandList() -> Result<RHICommandList*> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<RHICommandList*>::Err(ErrorCode::Unknown, "Device not initialized");
    }

    auto& swapchain = *impl_->swapchain_;
    auto& frameData = swapchain.GetCurrentFrame();

    // Reset the command pool for this frame's command buffer.
    VkResult result = vkResetCommandPool(impl_->device_, frameData.commandPool, 0);
    if (result != VK_SUCCESS) {
        return Result<RHICommandList*>::Err(VkResultToErrorCode(result),
                                            BuildVkErrorMessage("vkResetCommandPool", result));
    }

    // Create a new command list borrowing the current frame's command buffer.
    impl_->currentCommandList_ = std::make_unique<VulkanCommandList>(
        *this, frameData.commandBuffer, swapchain.GetCurrentImage(),
        swapchain.GetCurrentImageView(), swapchain.GetExtent());

    return Result<RHICommandList*>::Ok(impl_->currentCommandList_.get());
}

// ── Vulkan-specific accessors ───────────────────────────────────

VkDevice VulkanDevice::GetVkDevice() const noexcept {
    return impl_ ? impl_->device_ : VK_NULL_HANDLE;
}

VkPhysicalDevice VulkanDevice::GetVkPhysicalDevice() const noexcept {
    return impl_ ? impl_->physicalDevice_ : VK_NULL_HANDLE;
}

VkInstance VulkanDevice::GetVkInstance() const noexcept {
    return impl_ ? impl_->instance_.Get() : VK_NULL_HANDLE;
}

std::uint32_t VulkanDevice::GetGraphicsQueueFamily() const noexcept {
    return impl_ ? impl_->graphicsQueueFamily_ : 0;
}

VkFormat VulkanDevice::GetSwapchainFormat() const noexcept {
    return (impl_ && impl_->swapchain_) ? impl_->swapchain_->GetFormat() : VK_FORMAT_UNDEFINED;
}

// ── Resource creation ────────────────────────────────────────────

auto VulkanDevice::CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<BufferHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }

    auto bufferResult = VulkanBuffer::Create(impl_->physicalDevice_, impl_->device_, desc);
    if (bufferResult.IsErr()) {
        return Result<BufferHandle>::Err(bufferResult.GetError(),
                                         std::string(bufferResult.GetMessage()));
    }

    auto buffer = std::move(bufferResult).Unwrap();

    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    if (!impl_->freeBufferIndices_.empty()) {
        index = impl_->freeBufferIndices_.back();
        impl_->freeBufferIndices_.pop_back();
        generation = ++impl_->buffers_[index].generation;
        impl_->buffers_[index].buffer = std::move(buffer);
        impl_->buffers_[index].desc = desc;
    } else {
        index = static_cast<std::uint32_t>(impl_->buffers_.size());
        generation = 0;
        impl_->buffers_.push_back({std::move(buffer), generation, desc});
    }

    return Result<BufferHandle>::Ok(BufferHandle(index, generation));
}

void VulkanDevice::DestroyBuffer(BufferHandle handle) noexcept {
    if (!impl_ || !handle.IsValid())
        return;
    if (handle.index >= impl_->buffers_.size())
        return;

    auto& entry = impl_->buffers_[handle.index];
    if (entry.generation != handle.generation)
        return; // stale handle

    entry.buffer = VulkanBuffer{}; // destroy the Vulkan buffer
    ++entry.generation;            // invalidate old handles
    impl_->freeBufferIndices_.push_back(handle.index);
}

auto VulkanDevice::GetBuffer(BufferHandle handle) -> Result<std::reference_wrapper<VulkanBuffer>> {
    if (!impl_ || !handle.IsValid()) {
        return Result<std::reference_wrapper<VulkanBuffer>>::Err(
            ErrorCode::InvalidData, "Invalid buffer handle");
    }
    if (handle.index >= impl_->buffers_.size()) {
        return Result<std::reference_wrapper<VulkanBuffer>>::Err(
            ErrorCode::InvalidData, "Buffer handle index is out of range");
    }
    auto& entry = impl_->buffers_[handle.index];
    if (entry.generation != handle.generation || !entry.buffer.IsValid()) {
        return Result<std::reference_wrapper<VulkanBuffer>>::Err(
            ErrorCode::InvalidData, "Buffer handle is stale or destroyed");
    }
    return Result<std::reference_wrapper<VulkanBuffer>>::Ok(std::ref(entry.buffer));
}

// ── Shader module ────────────────────────────────────────────────

auto VulkanDevice::CreateShaderModule(const ShaderModuleDesc& desc) -> Result<ShaderHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<ShaderHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }

    // Validate descriptor.
    auto validationResult = rhi::Validate(desc);
    if (validationResult.IsErr()) {
        return Result<ShaderHandle>::Err(validationResult.GetError(),
                                         std::string(validationResult.GetMessage()));
    }

    VkShaderStageFlagBits vkStage = ToVkShaderStage(desc.stage);

    auto shaderResult = VulkanShaderModule::Create(impl_->device_, vkStage, desc.spirv, desc.debugName);
    if (shaderResult.IsErr()) {
        return Result<ShaderHandle>::Err(shaderResult.GetError(),
                                         std::string(shaderResult.GetMessage()));
    }

    auto shader = std::move(shaderResult).Unwrap();

    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    if (!impl_->freeShaderIndices_.empty()) {
        index = impl_->freeShaderIndices_.back();
        impl_->freeShaderIndices_.pop_back();
        generation = ++impl_->shaders_[index].generation;
        impl_->shaders_[index].shader = std::move(shader);
    } else {
        index = static_cast<std::uint32_t>(impl_->shaders_.size());
        generation = 0;
        impl_->shaders_.push_back({std::move(shader), generation});
    }

    return Result<ShaderHandle>::Ok(ShaderHandle(index, generation));
}

void VulkanDevice::DestroyShaderModule(ShaderHandle handle) noexcept {
    if (!impl_ || !handle.IsValid())
        return;
    if (handle.index >= impl_->shaders_.size())
        return;

    auto& entry = impl_->shaders_[handle.index];
    if (entry.generation != handle.generation)
        return; // stale handle

    entry.shader = VulkanShaderModule{}; // destroy the Vulkan shader module
    ++entry.generation;                  // invalidate old handles
    impl_->freeShaderIndices_.push_back(handle.index);
}

auto VulkanDevice::GetShaderModule(ShaderHandle handle)
    -> Result<std::reference_wrapper<VulkanShaderModule>> {
    if (!impl_ || !handle.IsValid()) {
        return Result<std::reference_wrapper<VulkanShaderModule>>::Err(
            ErrorCode::InvalidData, "Invalid shader handle");
    }
    if (handle.index >= impl_->shaders_.size()) {
        return Result<std::reference_wrapper<VulkanShaderModule>>::Err(
            ErrorCode::InvalidData, "Shader handle index is out of range");
    }
    auto& entry = impl_->shaders_[handle.index];
    if (entry.generation != handle.generation || !entry.shader.IsValid()) {
        return Result<std::reference_wrapper<VulkanShaderModule>>::Err(
            ErrorCode::InvalidData, "Shader handle is stale or destroyed");
    }
    return Result<std::reference_wrapper<VulkanShaderModule>>::Ok(std::ref(entry.shader));
}

// ── Pipeline layout ──────────────────────────────────────────────

auto VulkanDevice::CreatePipelineLayout(const PipelineLayoutDesc& desc) -> Result<PipelineHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<PipelineHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }

    auto layoutResult = VulkanPipelineLayout::Create(impl_->device_, desc.debugName);
    if (layoutResult.IsErr()) {
        return Result<PipelineHandle>::Err(layoutResult.GetError(),
                                           std::string(layoutResult.GetMessage()));
    }

    auto layout = std::move(layoutResult).Unwrap();

    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    if (!impl_->freePipelineLayoutIndices_.empty()) {
        index = impl_->freePipelineLayoutIndices_.back();
        impl_->freePipelineLayoutIndices_.pop_back();
        generation = ++impl_->pipelineLayouts_[index].generation;
        impl_->pipelineLayouts_[index].layout = std::move(layout);
    } else {
        index = static_cast<std::uint32_t>(impl_->pipelineLayouts_.size());
        generation = 0;
        impl_->pipelineLayouts_.push_back({std::move(layout), generation});
    }

    return Result<PipelineHandle>::Ok(PipelineHandle(index, generation));
}

void VulkanDevice::DestroyPipelineLayout(PipelineHandle handle) noexcept {
    if (!impl_ || !handle.IsValid())
        return;
    if (handle.index >= impl_->pipelineLayouts_.size())
        return;

    auto& entry = impl_->pipelineLayouts_[handle.index];
    if (entry.generation != handle.generation)
        return; // stale handle

    entry.layout = VulkanPipelineLayout{}; // destroy the Vulkan pipeline layout
    ++entry.generation;                    // invalidate old handles
    impl_->freePipelineLayoutIndices_.push_back(handle.index);
}

auto VulkanDevice::GetPipelineLayout(PipelineHandle handle)
    -> Result<std::reference_wrapper<VulkanPipelineLayout>> {
    if (!impl_ || !handle.IsValid()) {
        return Result<std::reference_wrapper<VulkanPipelineLayout>>::Err(
            ErrorCode::InvalidData, "Invalid pipeline layout handle");
    }
    if (handle.index >= impl_->pipelineLayouts_.size()) {
        return Result<std::reference_wrapper<VulkanPipelineLayout>>::Err(
            ErrorCode::InvalidData, "Pipeline layout handle index is out of range");
    }
    auto& entry = impl_->pipelineLayouts_[handle.index];
    if (entry.generation != handle.generation || !entry.layout.IsValid()) {
        return Result<std::reference_wrapper<VulkanPipelineLayout>>::Err(
            ErrorCode::InvalidData, "Pipeline layout handle is stale or destroyed");
    }
    return Result<std::reference_wrapper<VulkanPipelineLayout>>::Ok(std::ref(entry.layout));
}

// ── Graphics pipeline ─────────────────────────────────────────────

auto VulkanDevice::CreateGraphicsPipeline(const GraphicsPipelineDesc& desc)
    -> Result<PipelineHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<PipelineHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }

    // Validate descriptor.
    auto validationResult = rhi::Validate(desc);
    if (validationResult.IsErr()) {
        return Result<PipelineHandle>::Err(validationResult.GetError(),
                                           std::string(validationResult.GetMessage()));
    }

    // Validate handle ownership — all handles must be from this device.
    auto vertModule = GetShaderModule(desc.vertexShader);
    if (vertModule.IsErr()) {
        return Result<PipelineHandle>::Err(vertModule.GetError(),
                                           "GraphicsPipelineDesc: " +
                                               std::string(vertModule.GetMessage()));
    }
    auto fragModule = GetShaderModule(desc.fragmentShader);
    if (fragModule.IsErr()) {
        return Result<PipelineHandle>::Err(fragModule.GetError(),
                                           "GraphicsPipelineDesc: " +
                                               std::string(fragModule.GetMessage()));
    }
    auto pipelineLayout = GetPipelineLayout(desc.pipelineLayout);
    if (pipelineLayout.IsErr()) {
        return Result<PipelineHandle>::Err(pipelineLayout.GetError(),
                                           "GraphicsPipelineDesc: " +
                                               std::string(pipelineLayout.GetMessage()));
    }

    // Map RHI format to Vulkan format for the pipeline.
    VkFormat vkFormat = VK_FORMAT_UNDEFINED;
    switch (desc.colorAttachmentFormat) {
    case Format::B8G8R8A8_UNorm: vkFormat = VK_FORMAT_B8G8R8A8_UNORM; break;
    case Format::R8G8B8A8_UNorm: vkFormat = VK_FORMAT_R8G8B8A8_UNORM; break;
    case Format::B8G8R8A8_SRGB:  vkFormat = VK_FORMAT_B8G8R8A8_SRGB;  break;
    case Format::R8G8B8A8_SRGB:  vkFormat = VK_FORMAT_R8G8B8A8_SRGB;  break;
    default:
        return Result<PipelineHandle>::Err(ErrorCode::InvalidData,
                                           "GraphicsPipelineDesc: unsupported color attachment format");
    }

    // Convert vertex buffer layouts.
    std::vector<VkVertexInputBindingDescription> vkBindings;
    std::vector<VkVertexInputAttributeDescription> vkAttrs;
    for (const auto& vb : desc.vertexBuffers) {
        VkVertexInputBindingDescription binding{};
        binding.binding = vb.binding;
        binding.stride = vb.stride;
        binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
        vkBindings.push_back(binding);
        for (const auto& attr : vb.attributes) {
            VkVertexInputAttributeDescription vkAttr{};
            vkAttr.location = attr.location;
            vkAttr.binding = vb.binding;
            vkAttr.format = ToVkVertexFormat(attr.format);
            vkAttr.offset = attr.offset;
            vkAttrs.push_back(vkAttr);
        }
    }

    VulkanGraphicsPipeline::CreateInfo createInfo{};
    createInfo.device = impl_->device_;
    createInfo.vertexShader = vertModule.Unwrap().get().GetVkShaderModule();
    createInfo.fragmentShader = fragModule.Unwrap().get().GetVkShaderModule();
    createInfo.pipelineLayout = pipelineLayout.Unwrap().get().GetVkPipelineLayout();
    createInfo.colorAttachmentFormat = vkFormat;
    createInfo.topology = ToVkTopology(desc.topology);
    createInfo.vertexBindings = std::move(vkBindings);
    createInfo.vertexAttributes = std::move(vkAttrs);
    createInfo.debugName = desc.debugName;

    // width/height are not required by the RHI API — scope and viewport are dynamic state.
    // Use a non-zero dummy for validation (backend requires > 0).
    createInfo.width = 1;
    createInfo.height = 1;

    auto pipelineResult = VulkanGraphicsPipeline::Create(createInfo);
    if (pipelineResult.IsErr()) {
        return Result<PipelineHandle>::Err(pipelineResult.GetError(),
                                           std::string(pipelineResult.GetMessage()));
    }

    auto pipeline = std::move(pipelineResult).Unwrap();

    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    if (!impl_->freePipelineIndices_.empty()) {
        index = impl_->freePipelineIndices_.back();
        impl_->freePipelineIndices_.pop_back();
        generation = ++impl_->pipelines_[index].generation;
        impl_->pipelines_[index].pipeline = std::move(pipeline);
    } else {
        index = static_cast<std::uint32_t>(impl_->pipelines_.size());
        generation = 0;
        impl_->pipelines_.push_back({std::move(pipeline), generation});
    }

    return Result<PipelineHandle>::Ok(PipelineHandle(index, generation));
}

void VulkanDevice::DestroyGraphicsPipeline(PipelineHandle handle) noexcept {
    if (!impl_ || !handle.IsValid())
        return;
    if (handle.index >= impl_->pipelines_.size())
        return;

    auto& entry = impl_->pipelines_[handle.index];
    if (entry.generation != handle.generation)
        return; // stale handle

    entry.pipeline = VulkanGraphicsPipeline{}; // destroy the Vulkan pipeline
    ++entry.generation;                        // invalidate old handles
    impl_->freePipelineIndices_.push_back(handle.index);
}

auto VulkanDevice::GetGraphicsPipeline(PipelineHandle handle)
    -> Result<std::reference_wrapper<VulkanGraphicsPipeline>> {
    if (!impl_ || !handle.IsValid()) {
        return Result<std::reference_wrapper<VulkanGraphicsPipeline>>::Err(
            ErrorCode::InvalidData, "Invalid graphics pipeline handle");
    }
    if (handle.index >= impl_->pipelines_.size()) {
        return Result<std::reference_wrapper<VulkanGraphicsPipeline>>::Err(
            ErrorCode::InvalidData, "Graphics pipeline handle index is out of range");
    }
    auto& entry = impl_->pipelines_[handle.index];
    if (entry.generation != handle.generation || !entry.pipeline.IsValid()) {
        return Result<std::reference_wrapper<VulkanGraphicsPipeline>>::Err(
            ErrorCode::InvalidData, "Graphics pipeline handle is stale or destroyed");
    }
    return Result<std::reference_wrapper<VulkanGraphicsPipeline>>::Ok(std::ref(entry.pipeline));
}

// ── Buffer info / write / copy ──────────────────────────────────

auto VulkanDevice::GetBufferInfo(BufferHandle handle) const -> Result<BufferInfo> {
    if (!impl_ || !handle.IsValid()) {
        return Result<BufferInfo>::Err(ErrorCode::InvalidData, "GetBufferInfo: invalid handle");
    }
    if (handle.index >= impl_->buffers_.size()) {
        return Result<BufferInfo>::Err(ErrorCode::InvalidData, "GetBufferInfo: handle index out of range");
    }
    auto& entry = impl_->buffers_[handle.index];
    if (entry.generation != handle.generation) {
        return Result<BufferInfo>::Err(ErrorCode::InvalidData, "GetBufferInfo: stale handle");
    }

    BufferInfo info;
    info.size = entry.desc.size;
    info.usage = entry.desc.usage;
    info.memoryUsage = entry.desc.memoryUsage;
    return Result<BufferInfo>::Ok(info);
}

auto VulkanDevice::WriteBuffer(BufferHandle handle,
                                std::uint64_t offset,
                                std::span<const std::byte> data) -> Result<void> {
    if (!impl_ || !handle.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: invalid handle");
    }
    if (handle.index >= impl_->buffers_.size()) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: handle index out of range");
    }
    auto& entry = impl_->buffers_[handle.index];
    if (entry.generation != handle.generation) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: stale handle");
    }

    if (data.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: empty data span");
    }

    // Overflow check.
    if (offset + data.size() < offset) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: offset + size overflow");
    }

    // Bounds check.
    if (offset + data.size() > entry.desc.size) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: write exceeds buffer size");
    }

    // Only CPU-visible buffers can be written.
    if (!entry.buffer.IsMappable()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WriteBuffer: buffer is GPU-only, use CopyBuffer instead");
    }

    auto mapResult = entry.buffer.Map();
    if (mapResult.IsErr()) {
        return Result<void>::Err(mapResult.GetError(), std::string(mapResult.GetMessage()));
    }

    auto* mappedPtr = static_cast<std::byte*>(mapResult.Unwrap()) + offset;
    std::memcpy(mappedPtr, data.data(), data.size());
    entry.buffer.Unmap();

    return Result<void>::Ok();
}

auto VulkanDevice::CopyBuffer(BufferHandle src,
                               BufferHandle dst,
                               std::uint64_t srcOffset,
                               std::uint64_t dstOffset,
                               std::uint64_t size) -> Result<void> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }

    if (size == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "CopyBuffer: size must be > 0");
    }

    // Validate src handle.
    if (!src.IsValid() || src.index >= impl_->buffers_.size()) {
        return Result<void>::Err(ErrorCode::InvalidData, "CopyBuffer: invalid src handle");
    }
    auto& srcEntry = impl_->buffers_[src.index];
    if (srcEntry.generation != src.generation) {
        return Result<void>::Err(ErrorCode::InvalidData, "CopyBuffer: stale src handle");
    }
    if (!HasAnyFlag(srcEntry.desc.usage, BufferUsage::TransferSrc)) {
        return Result<void>::Err(ErrorCode::InvalidData, "CopyBuffer: src must have TransferSrc usage");
    }

    // Validate dst handle.
    if (!dst.IsValid() || dst.index >= impl_->buffers_.size()) {
        return Result<void>::Err(ErrorCode::InvalidData, "CopyBuffer: invalid dst handle");
    }
    auto& dstEntry = impl_->buffers_[dst.index];
    if (dstEntry.generation != dst.generation) {
        return Result<void>::Err(ErrorCode::InvalidData, "CopyBuffer: stale dst handle");
    }
    if (!HasAnyFlag(dstEntry.desc.usage, BufferUsage::TransferDst)) {
        return Result<void>::Err(ErrorCode::InvalidData, "CopyBuffer: dst must have TransferDst usage");
    }

    // Bounds check.
    if (srcOffset > srcEntry.desc.size || size > srcEntry.desc.size - srcOffset) {
        return Result<void>::Err(ErrorCode::InvalidData, "CopyBuffer: src range exceeds buffer size");
    }
    if (dstOffset > dstEntry.desc.size || size > dstEntry.desc.size - dstOffset) {
        return Result<void>::Err(ErrorCode::InvalidData, "CopyBuffer: dst range exceeds buffer size");
    }

    // Ensure persistent transient resources are created (lazy init, reused across calls).
    auto transientResult = impl_->EnsureTransientResources();
    if (transientResult.IsErr()) {
        return Result<void>::Err(transientResult.GetError(),
                                 std::string(transientResult.GetMessage()));
    }

    // Allocate a transient command buffer.
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = impl_->transientCommandPool_;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = 1;

    VkCommandBuffer cmdBuf = VK_NULL_HANDLE;
    VkResult result = vkAllocateCommandBuffers(impl_->device_, &allocInfo, &cmdBuf);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(VkResultToErrorCode(result),
                                 BuildVkErrorMessage("vkAllocateCommandBuffers (CopyBuffer)", result));
    }

    auto freeCommandBuffer = [&]() noexcept {
        if (cmdBuf != VK_NULL_HANDLE) {
            vkFreeCommandBuffers(impl_->device_, impl_->transientCommandPool_, 1, &cmdBuf);
            cmdBuf = VK_NULL_HANDLE;
        }
    };

    // Record copy command.
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    result = vkBeginCommandBuffer(cmdBuf, &beginInfo);
    if (result != VK_SUCCESS) {
        freeCommandBuffer();
        return Result<void>::Err(VkResultToErrorCode(result),
                                 BuildVkErrorMessage("vkBeginCommandBuffer (CopyBuffer)", result));
    }

    VkBufferCopy copyRegion{};
    copyRegion.srcOffset = srcOffset;
    copyRegion.dstOffset = dstOffset;
    copyRegion.size = size;
    vkCmdCopyBuffer(cmdBuf, srcEntry.buffer.GetVkBuffer(), dstEntry.buffer.GetVkBuffer(),
                    1, &copyRegion);

    result = vkEndCommandBuffer(cmdBuf);
    if (result != VK_SUCCESS) {
        freeCommandBuffer();
        return Result<void>::Err(VkResultToErrorCode(result),
                                 BuildVkErrorMessage("vkEndCommandBuffer (CopyBuffer)", result));
    }

    // Submit and wait on the persistent fence.
    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &cmdBuf;

    result = vkResetFences(impl_->device_, 1, &impl_->transientFence_);
    if (result != VK_SUCCESS) {
        freeCommandBuffer();
        return Result<void>::Err(VkResultToErrorCode(result),
                                 BuildVkErrorMessage("vkResetFences (CopyBuffer)", result));
    }

    result = vkQueueSubmit(impl_->graphicsQueue_, 1, &submitInfo, impl_->transientFence_);
    if (result != VK_SUCCESS) {
        freeCommandBuffer();
        return Result<void>::Err(VkResultToErrorCode(result),
                                 BuildVkErrorMessage("vkQueueSubmit (CopyBuffer)", result));
    }

    result = vkWaitForFences(impl_->device_, 1, &impl_->transientFence_, VK_TRUE, UINT64_MAX);
    if (result != VK_SUCCESS) {
        freeCommandBuffer();
        return Result<void>::Err(VkResultToErrorCode(result),
                                 BuildVkErrorMessage("vkWaitForFences (CopyBuffer)", result));
    }

    // Free the command buffer (pool survives for reuse).
    freeCommandBuffer();

    return Result<void>::Ok();
}

// ── Texture / Sampler (v0 stubs) ─────────────────────────────────

auto VulkanDevice::CreateTexture(const TextureDesc&) -> Result<TextureHandle> {
    return Result<TextureHandle>::Err(ErrorCode::Unknown, "CreateTexture: not implemented yet");
}

void VulkanDevice::DestroyTexture(TextureHandle) noexcept {}

auto VulkanDevice::CreateSampler(const SamplerDesc&) -> Result<SamplerHandle> {
    return Result<SamplerHandle>::Err(ErrorCode::Unknown, "CreateSampler: not implemented yet");
}

void VulkanDevice::DestroySampler(SamplerHandle) noexcept {}

} // namespace vulkan
} // namespace rhi
} // namespace duct

// ── Factory function (in RHI namespace) ─────────────────────────

namespace duct {
namespace rhi {

auto CreateRHIDevice(const RHIConfig& config, const platform::Window& window)
    -> Result<std::unique_ptr<RHIDevice>> {

    auto vulkanDevice = vulkan::VulkanDevice::Create(config, window);
    if (vulkanDevice.IsErr()) {
        return Result<std::unique_ptr<RHIDevice>>::Err(vulkanDevice.GetError(),
                                                       std::string(vulkanDevice.GetMessage()));
    }

    return Result<std::unique_ptr<RHIDevice>>::Ok(std::move(vulkanDevice).Unwrap());
}

} // namespace rhi
} // namespace duct
