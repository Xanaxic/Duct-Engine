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

        // 5. Destroy swapchain
        rhiSwapchain_.reset();
        swapchain_.reset();

        // 6. Destroy device
        if (device_ != VK_NULL_HANDLE) {
            vkDestroyDevice(device_, nullptr);
            device_ = VK_NULL_HANDLE;
        }

        // 7. Destroy surface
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
    auto [fbWidth, fbHeight] = window.GetFramebufferSize();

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
    auto device = std::unique_ptr<VulkanDevice>(new VulkanDevice());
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

// ── ClearAndPresent ─────────────────────────────────────────────

auto VulkanDevice::ClearAndPresent(const ClearColor& color) -> Result<void> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }

    auto cmdListResult = BeginCommandList();
    if (cmdListResult.IsErr()) {
        return Result<void>::Err(cmdListResult.GetError(), std::string(cmdListResult.GetMessage()));
    }
    auto* cmdList = static_cast<VulkanCommandList*>(cmdListResult.Unwrap());

    // Begin recording.
    auto beginResult = cmdList->Begin();
    if (beginResult.IsErr())
        return beginResult;

    // Begin rendering (handles UNDEFINED→COLOR_ATTACHMENT barrier internally).
    RenderingInfo renderingInfo{};
    renderingInfo.colorAttachment.clearColor = color;
    renderingInfo.renderWidth = impl_->swapchain_->GetExtent().width;
    renderingInfo.renderHeight = impl_->swapchain_->GetExtent().height;

    auto renderResult = cmdList->BeginRendering(renderingInfo);
    if (renderResult.IsErr())
        return renderResult;

    auto endRenderResult = cmdList->EndRendering();
    if (endRenderResult.IsErr())
        return endRenderResult;

    // End recording.
    auto endResult = cmdList->End();
    if (endResult.IsErr())
        return endResult;

    return SubmitAndPresent(*cmdList);
}

// ── SubmitAndPresent ────────────────────────────────────────────

auto VulkanDevice::SubmitAndPresent(VulkanCommandList& cmdList) -> Result<void> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }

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
    VkCommandBuffer cmdBuf = cmdList.GetVkCommandBuffer();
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

const RHISwapchain* VulkanDevice::GetSwapchain() const noexcept {
    return impl_ ? impl_->rhiSwapchain_.get() : nullptr;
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

    std::uint32_t index;
    std::uint32_t generation;

    if (!impl_->freeBufferIndices_.empty()) {
        index = impl_->freeBufferIndices_.back();
        impl_->freeBufferIndices_.pop_back();
        generation = ++impl_->buffers_[index].generation;
        impl_->buffers_[index].buffer = std::move(buffer);
    } else {
        index = static_cast<std::uint32_t>(impl_->buffers_.size());
        generation = 0;
        impl_->buffers_.push_back({std::move(buffer), generation});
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

VulkanBuffer* VulkanDevice::GetBuffer(BufferHandle handle) noexcept {
    if (!impl_ || !handle.IsValid())
        return nullptr;
    if (handle.index >= impl_->buffers_.size())
        return nullptr;
    auto& entry = impl_->buffers_[handle.index];
    if (entry.generation != handle.generation)
        return nullptr;
    return entry.buffer.IsValid() ? &entry.buffer : nullptr;
}

// ── Shader module ────────────────────────────────────────────────

auto VulkanDevice::CreateShaderModule(VkShaderStageFlagBits stage,
                                      std::span<const std::byte> spirvBytes, const char* debugName)
    -> Result<ShaderHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<ShaderHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }

    auto shaderResult = VulkanShaderModule::Create(impl_->device_, stage, spirvBytes, debugName);
    if (shaderResult.IsErr()) {
        return Result<ShaderHandle>::Err(shaderResult.GetError(),
                                         std::string(shaderResult.GetMessage()));
    }

    auto shader = std::move(shaderResult).Unwrap();

    std::uint32_t index;
    std::uint32_t generation;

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

VulkanShaderModule* VulkanDevice::GetShaderModule(ShaderHandle handle) noexcept {
    if (!impl_ || !handle.IsValid())
        return nullptr;
    if (handle.index >= impl_->shaders_.size())
        return nullptr;
    auto& entry = impl_->shaders_[handle.index];
    if (entry.generation != handle.generation)
        return nullptr;
    return entry.shader.IsValid() ? &entry.shader : nullptr;
}

// ── Pipeline layout ──────────────────────────────────────────────

auto VulkanDevice::CreatePipelineLayout(const char* debugName) -> Result<PipelineHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<PipelineHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }

    auto layoutResult = VulkanPipelineLayout::Create(impl_->device_, debugName);
    if (layoutResult.IsErr()) {
        return Result<PipelineHandle>::Err(layoutResult.GetError(),
                                           std::string(layoutResult.GetMessage()));
    }

    auto layout = std::move(layoutResult).Unwrap();

    std::uint32_t index;
    std::uint32_t generation;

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

VulkanPipelineLayout* VulkanDevice::GetPipelineLayout(PipelineHandle handle) noexcept {
    if (!impl_ || !handle.IsValid())
        return nullptr;
    if (handle.index >= impl_->pipelineLayouts_.size())
        return nullptr;
    auto& entry = impl_->pipelineLayouts_[handle.index];
    if (entry.generation != handle.generation)
        return nullptr;
    return entry.layout.IsValid() ? &entry.layout : nullptr;
}

// ── Graphics pipeline ─────────────────────────────────────────────

auto VulkanDevice::CreateGraphicsPipeline(VkShaderModule vertexShader,
                                          VkShaderModule fragmentShader,
                                          PipelineHandle pipelineLayoutHandle,
                                          VkFormat colorAttachmentFormat, std::uint32_t width,
                                          std::uint32_t height, const char* debugName)
    -> Result<PipelineHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<PipelineHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }

    // Validate pipeline layout handle
    auto* pipelineLayout = GetPipelineLayout(pipelineLayoutHandle);
    if (!pipelineLayout) {
        return Result<PipelineHandle>::Err(ErrorCode::InvalidData,
                                           "Invalid pipeline layout handle");
    }

    VulkanGraphicsPipeline::CreateInfo createInfo{};
    createInfo.device = impl_->device_;
    createInfo.vertexShader = vertexShader;
    createInfo.fragmentShader = fragmentShader;
    createInfo.pipelineLayout = pipelineLayout->GetVkPipelineLayout();
    createInfo.colorAttachmentFormat = colorAttachmentFormat;
    createInfo.width = width;
    createInfo.height = height;
    createInfo.debugName = debugName;

    auto pipelineResult = VulkanGraphicsPipeline::Create(createInfo);
    if (pipelineResult.IsErr()) {
        return Result<PipelineHandle>::Err(pipelineResult.GetError(),
                                           std::string(pipelineResult.GetMessage()));
    }

    auto pipeline = std::move(pipelineResult).Unwrap();

    std::uint32_t index;
    std::uint32_t generation;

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

VulkanGraphicsPipeline* VulkanDevice::GetGraphicsPipeline(PipelineHandle handle) noexcept {
    if (!impl_ || !handle.IsValid())
        return nullptr;
    if (handle.index >= impl_->pipelines_.size())
        return nullptr;
    auto& entry = impl_->pipelines_[handle.index];
    if (entry.generation != handle.generation)
        return nullptr;
    return entry.pipeline.IsValid() ? &entry.pipeline : nullptr;
}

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
