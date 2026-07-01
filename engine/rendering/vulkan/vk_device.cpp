#include "vk_device.h"

#include "vk_buffer.h"
#include "vk_command_list.h"
#include "vk_common.h"
#include "vk_descriptor_binder.h"
#include "vk_descriptor_pool_manager.h"
#include "vk_frame.h"
#include "vk_frame_executor.h"
#include "vk_instance.h"
#include "vk_physical_device.h"
#include "vk_pipeline_manager.h"
#include "vk_resource_manager.h"
#include "vk_sampler.h"
#include "vk_swapchain.h"
#include "vk_sync.h"
#include "vk_texture.h"

#include "engine/core/log/log.h"
#include "engine/platform/vulkan_surface.h"
#include "engine/rendering/rhi/rhi_swapchain.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace duct::rhi::vulkan {

namespace {

[[nodiscard]] auto VulkanDeviceExtensionSupported(VkPhysicalDevice device,
                                                  const char* extensionName) -> bool {
    std::uint32_t extensionCount = 0;
    const VkResult countResult =
        vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionCount, nullptr);
    if (countResult != VK_SUCCESS) {
        return false;
    }
    std::vector<VkExtensionProperties> extensions(extensionCount);
    const VkResult fillResult =
        vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionCount, extensions.data());
    if (fillResult != VK_SUCCESS) {
        return false;
    }
    return std::any_of(extensions.begin(), extensions.end(), [extensionName](const auto& ext) {
        return std::strcmp(ext.extensionName, extensionName) == 0;
    });
}

[[nodiscard]] auto FromVkSwapchainFormat(VkFormat format) noexcept -> Format {
    switch (format) {
    case VK_FORMAT_B8G8R8A8_UNORM:
        return Format::B8G8R8A8_UNorm;
    case VK_FORMAT_R8G8B8A8_UNORM:
        return Format::R8G8B8A8_UNorm;
    case VK_FORMAT_B8G8R8A8_SRGB:
        return Format::B8G8R8A8_SRGB;
    case VK_FORMAT_R8G8B8A8_SRGB:
        return Format::R8G8B8A8_SRGB;
    case VK_FORMAT_R16G16B16A16_SFLOAT:
        return Format::R16G16B16A16_SFloat;
    case VK_FORMAT_R16G16_SFLOAT:
        return Format::R16G16_SFloat;
    default:
        return Format::Undefined;
    }
}

[[nodiscard]] auto TextureCopyBytesPerPixel(Format format) -> Result<std::uint32_t> {
    switch (format) {
    case Format::B8G8R8A8_UNorm:
    case Format::R8G8B8A8_UNorm:
    case Format::B8G8R8A8_SRGB:
    case Format::R8G8B8A8_SRGB:
    case Format::R16G16_SFloat:
        return Result<std::uint32_t>::Ok(4);
    case Format::R16G16B16A16_SFloat:
        return Result<std::uint32_t>::Ok(8);
    case Format::Undefined:
    case Format::D32_SFloat:
    case Format::D16_UNorm:
        break;
    }
    return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                      "CopyBufferToTexture: unsupported destination format");
}

// Bytes-per-pixel for the formats supported by texture readback v0 (spec §5.2):
// RGBA8/BGRA8 = R8G8B8A8/B8G8R8A8 UNorm/SRGB, RGBA16F = R16G16B16A16_SFloat,
// R16G16F = R16G16_SFloat.
// Depth/stencil and compressed formats use a different aspect mask / layout and are an explicit
// follow-up gap — they return an error rather than being silently mishandled.
[[nodiscard]] auto ReadbackBytesPerPixel(Format format) -> Result<std::uint32_t> {
    switch (format) {
    case Format::R8G8B8A8_UNorm:
    case Format::R8G8B8A8_SRGB:
    case Format::B8G8R8A8_UNorm:
    case Format::B8G8R8A8_SRGB:
    case Format::R16G16_SFloat:
        return Result<std::uint32_t>::Ok(4);
    case Format::R16G16B16A16_SFloat:
        return Result<std::uint32_t>::Ok(8);
    case Format::Undefined:
    case Format::D32_SFloat:
    case Format::D16_UNorm:
        break;
    }
    return Result<std::uint32_t>::Err(
        ErrorCode::InvalidData, "CopyTextureToBuffer: unsupported source format for readback");
}

[[nodiscard]] auto MipExtent(std::uint32_t baseExtent, std::uint32_t mipLevel) noexcept
    -> std::uint32_t {
    return std::max(1u, baseExtent >> mipLevel);
}

[[nodiscard]] auto BuildBindlessFeatureSupport(const PhysicalDeviceInfo& info) noexcept
    -> VulkanBindlessFeatureSupport {
    const auto& features12 = info.features12;
    const auto& properties = info.descriptorIndexingProperties;
    return VulkanBindlessFeatureSupport{
        .descriptorIndexingFeatureSet = info.properties.apiVersion >= VK_API_VERSION_1_2,
        .runtimeDescriptorArray = features12.runtimeDescriptorArray == VK_TRUE,
        .descriptorBindingPartiallyBound = features12.descriptorBindingPartiallyBound == VK_TRUE,
        .descriptorBindingSampledImageUpdateAfterBind =
            features12.descriptorBindingSampledImageUpdateAfterBind == VK_TRUE,
        .descriptorBindingStorageBufferUpdateAfterBind =
            features12.descriptorBindingStorageBufferUpdateAfterBind == VK_TRUE,
        .descriptorBindingStorageImageUpdateAfterBind =
            features12.descriptorBindingStorageImageUpdateAfterBind == VK_TRUE,
        .descriptorBindingVariableDescriptorCount =
            features12.descriptorBindingVariableDescriptorCount == VK_TRUE,
        .descriptorBindingUpdateUnusedWhilePending =
            features12.descriptorBindingUpdateUnusedWhilePending == VK_TRUE,
        .shaderSampledImageArrayNonUniformIndexing =
            features12.shaderSampledImageArrayNonUniformIndexing == VK_TRUE,
        .shaderStorageBufferArrayNonUniformIndexing =
            features12.shaderStorageBufferArrayNonUniformIndexing == VK_TRUE,
        .shaderStorageImageArrayNonUniformIndexing =
            features12.shaderStorageImageArrayNonUniformIndexing == VK_TRUE,
        .maxUpdateAfterBindSampledImages = properties.maxDescriptorSetUpdateAfterBindSampledImages,
        .maxUpdateAfterBindStorageImages = properties.maxDescriptorSetUpdateAfterBindStorageImages,
        .maxUpdateAfterBindStorageBuffers =
            properties.maxDescriptorSetUpdateAfterBindStorageBuffers,
        .maxUpdateAfterBindSamplers = properties.maxDescriptorSetUpdateAfterBindSamplers,
    };
}

[[nodiscard]] auto SupportsVulkanBindlessBaseline(const VulkanBindlessFeatureSupport& support)
    -> bool {
    constexpr std::array<VulkanBindlessRequirement, 4> kBaselineRequirements = {{
        {.tableRole = "BindlessSampledTextures",
         .tableKind = VulkanBindlessTableKind::SampledImage,
         .capacity = 1},
        {.tableRole = "BindlessStorageTextures",
         .tableKind = VulkanBindlessTableKind::StorageImage,
         .capacity = 1},
        {.tableRole = "BindlessBuffers",
         .tableKind = VulkanBindlessTableKind::StorageBuffer,
         .capacity = 1},
        {.tableRole = "BindlessSamplers",
         .tableKind = VulkanBindlessTableKind::Sampler,
         .capacity = 1},
    }};

    return std::all_of(kBaselineRequirements.begin(), kBaselineRequirements.end(),
                       [&support](const VulkanBindlessRequirement& requirement) {
                           return ValidateVulkanBindlessBaseline(support, requirement).IsOk();
                       });
}

} // namespace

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
        return FromVkSwapchainFormat(swapchain_->GetFormat());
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
            const VkResult waitResult = vkDeviceWaitIdle(device_);
            RecordVkFailure("vkDeviceWaitIdle", waitResult);
        }

        frameExecutor_.Shutdown();

        pipelineManager_.Shutdown();
        descriptorBinder_.Shutdown();
        resourceManager_.Shutdown();

        DestroyTransientResources();

        rhiSwapchain_.reset();
        swapchain_.reset();

        if (device_ != VK_NULL_HANDLE) {
            vkDestroyDevice(device_, nullptr);
            device_ = VK_NULL_HANDLE;
        }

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

    // Depth attachment format selected during physical device probing.
    Format preferredDepthFormat_ = Format::Undefined;

    RHIFeatureProfile featureProfile_{};
    DeviceLostObserverRegistry deviceLostObservers_{};

    std::unique_ptr<VulkanSwapchain> swapchain_;
    std::unique_ptr<VulkanRHISwapchain> rhiSwapchain_;
    VulkanFrameExecutor frameExecutor_;
    VulkanResourceManager resourceManager_;
    VulkanDescriptorBinder descriptorBinder_;
    VulkanPipelineManager pipelineManager_;

    void RecordDeviceLost(std::string message) {
        if (deviceLostObservers_.HasDeviceLost()) {
            return;
        }
        DUCT_LOG_ERROR(log::Category{"Vulkan"}, "%s", message.c_str());
        deviceLostObservers_.NotifyOnce(DeviceLostInfo{
            .error = ErrorCode::DeviceLost,
            .message = std::move(message),
        });
    }

    void RecordVkFailure(const char* operation, VkResult result) {
        if (result == VK_ERROR_DEVICE_LOST) {
            RecordDeviceLost(BuildVkErrorMessage(operation, result));
        }
    }

    [[nodiscard]] auto DeviceLostMessage(const char* operation) const -> std::string {
        std::string message = operation;
        message += ": Vulkan device is lost";
        const auto& lostInfo = deviceLostObservers_.GetDeviceLostInfo();
        if (!lostInfo.message.empty()) {
            message += " (";
            message += lostInfo.message;
            message += ")";
        }
        return message;
    }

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

auto VulkanDevice::GetFeatureProfile() const noexcept -> const RHIFeatureProfile& {
    assert(impl_ && "VulkanDevice::GetFeatureProfile called before initialization");
    return impl_->featureProfile_;
}

bool VulkanDevice::IsDeviceLost() const noexcept {
    return impl_ && impl_->deviceLostObservers_.HasDeviceLost();
}

auto VulkanDevice::RegisterDeviceLostObserver(DeviceLostObserverCallback callback)
    -> Result<DeviceLostObserverId> {
    if (!impl_) {
        return Result<DeviceLostObserverId>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->deviceLostObservers_.Register(std::move(callback));
}

void VulkanDevice::UnregisterDeviceLostObserver(DeviceLostObserverId id) noexcept {
    if (!impl_) {
        return;
    }
    impl_->deviceLostObservers_.Unregister(id);
}

auto VulkanDevice::GetPreferredDepthFormat() const noexcept -> Format {
    return impl_ ? impl_->preferredDepthFormat_ : Format::Undefined;
}

auto VulkanDevice::IsDepthFormatSupported(Format format) const noexcept -> bool {
    if (!impl_ || impl_->physicalDevice_ == VK_NULL_HANDLE || !IsDepthFormat(format)) {
        return false;
    }
    return detail::ProbeDepthAttachmentSupport(impl_->physicalDevice_, format);
}

// ── VulkanDevice::Create ────────────────────────────────────────

auto VulkanDevice::Create(const RHIConfig& config, const AdapterInfo& adapter,
                          const platform::Window& window) -> Result<std::unique_ptr<VulkanDevice>> {

    auto impl = std::make_unique<Impl>();
    std::uint32_t requestedFramesInFlight = config.maxFramesInFlight;
    if (requestedFramesInFlight == 0) {
        requestedFramesInFlight = 1;
    }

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
    auto physicalDeviceResult =
        SelectPhysicalDevice(impl->instance_.Get(), impl->surface_, adapter);
    if (physicalDeviceResult.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            physicalDeviceResult.GetError(), std::string(physicalDeviceResult.GetMessage()));
    }
    const auto& physicalInfo = physicalDeviceResult.Unwrap();
    impl->physicalDevice_ = physicalInfo.device;
    impl->graphicsQueueFamily_ = physicalInfo.graphicsQueueFamily;
    impl->presentQueueFamily_ = physicalInfo.presentQueueFamily;
    impl->preferredDepthFormat_ = physicalInfo.preferredDepthFormat;
    const bool supportsMemoryBudget =
        VulkanDeviceExtensionSupported(impl->physicalDevice_, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    const bool supportsBufferDeviceAddress = physicalInfo.features12.bufferDeviceAddress == VK_TRUE;
    const VulkanBindlessFeatureSupport bindlessSupport = BuildBindlessFeatureSupport(physicalInfo);
    const bool supportsBindlessBaseline = SupportsVulkanBindlessBaseline(bindlessSupport);
    impl->featureProfile_ = RHIFeatureProfile{
        .backend = Backend::Vulkan,
        .maxPushConstantBytes = physicalInfo.properties.limits.maxPushConstantsSize,
        .maxBindGroups = physicalInfo.properties.limits.maxBoundDescriptorSets,
        .supportsSeparateTextureSampler = false,
        .supportsCombinedImageSampler = true,
        .supportsDedicatedCopyQueue = false,
        .supportsBindless = supportsBindlessBaseline,
        .supportsDeviceLocalHostVisibleMemory = false,
        .supportsBufferDeviceAddress = supportsBufferDeviceAddress,
        .supportsMemoryBudget = supportsMemoryBudget,
        .limits =
            RHIDeviceLimits{
                .nonCoherentAtomSize = physicalInfo.properties.limits.nonCoherentAtomSize,
                .dynamicUniformBufferOffsetAlignment =
                    physicalInfo.properties.limits.minUniformBufferOffsetAlignment,
                .dynamicStorageBufferOffsetAlignment =
                    physicalInfo.properties.limits.minStorageBufferOffsetAlignment,
                .bufferCopyOffsetAlignment =
                    physicalInfo.properties.limits.optimalBufferCopyOffsetAlignment,
                .bufferCopyRowPitchAlignment =
                    physicalInfo.properties.limits.optimalBufferCopyRowPitchAlignment,
                .placedBufferAlignment = physicalInfo.properties.limits.bufferImageGranularity,
                .placedTextureAlignment = physicalInfo.properties.limits.bufferImageGranularity,
                .backingBlockAlignment = physicalInfo.properties.limits.bufferImageGranularity,
            },
    };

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

    VkPhysicalDeviceVulkan12Features vulkan12Feature{};
    vulkan12Feature.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    vulkan12Feature.bufferDeviceAddress = supportsBufferDeviceAddress ? VK_TRUE : VK_FALSE;
    if (supportsBindlessBaseline) {
        vulkan12Feature.runtimeDescriptorArray = VK_TRUE;
        vulkan12Feature.descriptorBindingPartiallyBound = VK_TRUE;
        vulkan12Feature.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
        vulkan12Feature.descriptorBindingStorageBufferUpdateAfterBind = VK_TRUE;
        vulkan12Feature.descriptorBindingStorageImageUpdateAfterBind = VK_TRUE;
        vulkan12Feature.descriptorBindingVariableDescriptorCount = VK_TRUE;
        vulkan12Feature.descriptorBindingUpdateUnusedWhilePending = VK_TRUE;
        vulkan12Feature.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
        vulkan12Feature.shaderStorageBufferArrayNonUniformIndexing = VK_TRUE;
        vulkan12Feature.shaderStorageImageArrayNonUniformIndexing = VK_TRUE;
    }
    vulkan12Feature.pNext = &synchronization2Feature;

    VkPhysicalDeviceFeatures deviceFeatures{};

    VkDeviceCreateInfo deviceCreateInfo{};
    deviceCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    deviceCreateInfo.pNext = &vulkan12Feature;
    deviceCreateInfo.queueCreateInfoCount = static_cast<std::uint32_t>(queueCreateInfos.size());
    deviceCreateInfo.pQueueCreateInfos = queueCreateInfos.data();
    deviceCreateInfo.pEnabledFeatures = &deviceFeatures;

    // Required device extensions.
    std::vector<const char*> deviceExtensions = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
    };
    if (supportsMemoryBudget) {
        deviceExtensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    }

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
    auto* implRaw = impl.get();
    auto resourceManagerInit = impl->resourceManager_.Init(VulkanResourceManagerInitInfo{
        .device = impl->device_,
        .physicalDevice = impl->physicalDevice_,
        .allocatorInfo =
            VulkanGpuAllocatorInitInfo{
                .instance = impl->instance_.Get(),
                .physicalDevice = impl->physicalDevice_,
                .device = impl->device_,
                .vulkanApiVersion = VK_API_VERSION_1_3,
                .enableMemoryBudget = supportsMemoryBudget,
                .enableBufferDeviceAddress = supportsBufferDeviceAddress,
            },
        .callbacks = VulkanResourceManagerCallbacks{
            .isDeviceLost = [implRaw]() -> bool {
                return implRaw->deviceLostObservers_.HasDeviceLost();
            },
            .deviceLostMessage = [implRaw](const char* operation) -> std::string {
                return implRaw->DeviceLostMessage(operation);
            },
            .canDestroyImmediately = [implRaw]() -> bool {
                return implRaw->frameExecutor_.CanDestroyImmediately();
            },
            .getRetirementSlot = [implRaw](std::uint32_t bucketCount) -> std::uint32_t {
                return implRaw->frameExecutor_.GetRetirementSlot(bucketCount);
            },
        },
    });
    if (resourceManagerInit.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            resourceManagerInit.GetError(), std::string(resourceManagerInit.GetMessage()));
    }
    impl->featureProfile_.supportsDeviceLocalHostVisibleMemory =
        impl->resourceManager_.SupportsDeviceLocalHostVisible();

    auto descriptorBinderInit = impl->descriptorBinder_.Init(VulkanDescriptorBinderInitInfo{
        .device = impl->device_,
        .callbacks = VulkanDescriptorBinderCallbacks{
            .isDeviceLost = [implRaw]() -> bool {
                return implRaw->deviceLostObservers_.HasDeviceLost();
            },
            .deviceLostMessage = [implRaw](const char* operation) -> std::string {
                return implRaw->DeviceLostMessage(operation);
            },
            .getBuffer =
                [implRaw](BufferHandle handle) -> Result<std::reference_wrapper<VulkanBuffer>> {
                return implRaw->resourceManager_.GetBuffer(handle);
            },
            .getBufferInfo = [implRaw](BufferHandle handle) -> Result<BufferInfo> {
                return implRaw->resourceManager_.GetBufferInfo(handle);
            },
            .getTexture =
                [implRaw](TextureHandle handle) -> Result<std::reference_wrapper<VulkanTexture>> {
                return implRaw->resourceManager_.GetTexture(handle);
            },
            .getTextureInfo = [implRaw](TextureHandle handle) -> Result<TextureInfo> {
                return implRaw->resourceManager_.GetTextureInfo(handle);
            },
            .getSampler =
                [implRaw](SamplerHandle handle) -> Result<std::reference_wrapper<VulkanSampler>> {
                return implRaw->resourceManager_.GetSampler(handle);
            },
        },
    });
    if (descriptorBinderInit.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            descriptorBinderInit.GetError(), std::string(descriptorBinderInit.GetMessage()));
    }

    auto pipelineManagerInit = impl->pipelineManager_.Init(VulkanPipelineManagerInitInfo{
        .device = impl->device_,
        .maxBindGroups = impl->featureProfile_.maxBindGroups,
        .maxPushConstantBytes = impl->featureProfile_.maxPushConstantBytes,
        .callbacks = VulkanPipelineManagerCallbacks{
            .isDeviceLost = [implRaw]() -> bool {
                return implRaw->deviceLostObservers_.HasDeviceLost();
            },
            .deviceLostMessage = [implRaw](const char* operation) -> std::string {
                return implRaw->DeviceLostMessage(operation);
            },
            .getDescriptorLayout = [implRaw](BindGroupLayoutHandle handle)
                -> Result<std::reference_wrapper<VulkanDescriptorLayout>> {
                return implRaw->descriptorBinder_.GetDescriptorLayout(handle);
            },
        },
    });
    if (pipelineManagerInit.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            pipelineManagerInit.GetError(), std::string(pipelineManagerInit.GetMessage()));
    }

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
        impl->presentQueueFamily_, requestedFramesInFlight, config.preferredPresentMode, fbWidth,
        fbHeight);

    if (swapchainResult.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            swapchainResult.GetError(), std::string(swapchainResult.GetMessage()));
    }

    impl->swapchain_ = std::make_unique<VulkanSwapchain>(std::move(swapchainResult).Unwrap());
    impl->rhiSwapchain_ = std::make_unique<VulkanRHISwapchain>(*impl->swapchain_);

    // ── Build the device ────────────────────────────────────────
    auto device = std::make_unique<VulkanDevice>();
    auto frameExecutorInit = impl->frameExecutor_.Init(VulkanFrameExecutorInitInfo{
        .device = impl->device_,
        .graphicsQueue = impl->graphicsQueue_,
        .presentQueue = impl->presentQueue_,
        .graphicsQueueFamily = impl->graphicsQueueFamily_,
        .ownerDevice = *device,
        .swapchain = *impl->swapchain_,
        .callbacks = VulkanFrameExecutorCallbacks{
            .isDeviceLost = [implRaw]() -> bool {
                return implRaw->deviceLostObservers_.HasDeviceLost();
            },
            .deviceLostMessage = [implRaw](const char* operation) -> std::string {
                return implRaw->DeviceLostMessage(operation);
            },
            .recordDeviceLost =
                [implRaw](std::string message) { implRaw->RecordDeviceLost(std::move(message)); },
            .recordVkFailure =
                [implRaw](const char* operation, VkResult result) {
                    implRaw->RecordVkFailure(operation, result);
                },
            .flushRetirementBucket =
                [implRaw](std::uint32_t slot) {
                    implRaw->resourceManager_.FlushRetirementBucket(slot);
                },
            .flushAllRetiredObjects =
                [implRaw]() { implRaw->resourceManager_.FlushAllRetiredObjects(); },
            .resizeRetirementBuckets =
                [implRaw](std::uint32_t frameCount) {
                    implRaw->resourceManager_.ResizeRetirementBuckets(frameCount);
                },
            .commitTextureLayout =
                [implRaw](TextureHandle handle, VkImageLayout layout) {
                    implRaw->resourceManager_.SetTextureLayout(handle, layout);
                },
        },
    });
    if (frameExecutorInit.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            frameExecutorInit.GetError(), std::string(frameExecutorInit.GetMessage()));
    }
    device->impl_ = std::move(impl);

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "VulkanDevice initialized successfully");
    return Result<std::unique_ptr<VulkanDevice>>::Ok(std::move(device));
}

// ── BeginFrame ──────────────────────────────────────────────────

auto VulkanDevice::BeginFrame() -> Result<void> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->frameExecutor_.BeginFrame();
}

// ── AbortFrame ──────────────────────────────────────────────────

auto VulkanDevice::AbortFrame() noexcept -> void {
    if (!impl_ || !impl_->swapchain_) {
        return;
    }
    impl_->frameExecutor_.AbortFrame();
}

// ── SubmitAndPresent ────────────────────────────────────────────

auto VulkanDevice::SubmitAndPresent(RHICommandList& cmdList) -> Result<void> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->frameExecutor_.SubmitAndPresent(cmdList);
}

// ── WaitIdle ────────────────────────────────────────────────────

void VulkanDevice::WaitIdle() noexcept {
    if (impl_ && impl_->device_ != VK_NULL_HANDLE) {
        impl_->frameExecutor_.WaitIdle();
    }
}

auto VulkanDevice::WaitForFrameCompletion(FrameResourceContext context) -> Result<void> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->frameExecutor_.WaitForFrameCompletion(context);
}

auto VulkanDevice::GetLastSubmittedGpuProgress() const noexcept -> GpuProgressValue {
    return impl_ ? impl_->frameExecutor_.GetLastSubmittedGpuProgress() : GpuProgressValue{};
}

auto VulkanDevice::GetCompletedGpuProgress() const noexcept -> GpuProgressValue {
    return impl_ ? impl_->frameExecutor_.GetCompletedGpuProgress() : GpuProgressValue{};
}

auto VulkanDevice::IsGpuProgressRetired(GpuProgressValue value) const noexcept -> bool {
    return impl_ && impl_->frameExecutor_.IsGpuProgressRetired(value);
}

auto VulkanDevice::IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
    GpuQueueClass queue, const char* debugName) -> Result<GpuRetirementToken> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<GpuRetirementToken>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->frameExecutor_.IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
        queue, debugName);
}

auto VulkanDevice::CaptureResourceLeakReport() const -> RhiResourceLeakReport {
    if (!impl_) {
        return {};
    }
    return impl_->resourceManager_.CaptureResourceLeakReport();
}

auto VulkanDevice::CaptureDescriptorHeapDiagnostics() const -> RhiDescriptorHeapDiagnostics {
    RhiDescriptorHeapDiagnostics diagnostics;
    diagnostics.diagnostic =
        "Vulkan uses bounded descriptor pools, not fixed D3D12-style descriptor heaps";
    return diagnostics;
}

// ── OnFramebufferResize ─────────────────────────────────────────

void VulkanDevice::OnFramebufferResize(std::uint32_t width, std::uint32_t height) {
    if (!impl_) {
        return;
    }
    impl_->frameExecutor_.OnFramebufferResize(width, height);
}

// ── GetSwapchain ────────────────────────────────────────────────

auto VulkanDevice::GetSwapchain() const -> Result<std::reference_wrapper<const RHISwapchain>> {
    if (!impl_ || !impl_->rhiSwapchain_) {
        return Result<std::reference_wrapper<const RHISwapchain>>::Err(ErrorCode::Unknown,
                                                                       "Swapchain not available");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<std::reference_wrapper<const RHISwapchain>>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetSwapchain"));
    }
    return Result<std::reference_wrapper<const RHISwapchain>>::Ok(std::cref(*impl_->rhiSwapchain_));
}

// ── GetFrameResourceContext ──────────────────────────────────────

auto VulkanDevice::GetFrameResourceContext() const -> Result<FrameResourceContext> {
    if (!impl_) {
        return Result<FrameResourceContext>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->frameExecutor_.GetFrameResourceContext();
}

// ── BeginCommandList ──────────────────────────────────────────────

auto VulkanDevice::BeginCommandList() -> Result<RHICommandList*> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<RHICommandList*>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->frameExecutor_.BeginCommandList();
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
    if (!impl_) {
        return Result<BufferHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->resourceManager_.CreateBuffer(desc);
}

auto VulkanDevice::AllocateBackingBlock(const RhiBackingBlockDesc& desc)
    -> Result<RhiBackingBlockHandle> {
    if (!impl_) {
        return Result<RhiBackingBlockHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->resourceManager_.AllocateBackingBlock(desc);
}

void VulkanDevice::ReleaseBackingBlock(RhiBackingBlockHandle handle) noexcept {
    if (impl_) {
        impl_->resourceManager_.ReleaseBackingBlock(handle);
    }
}

auto VulkanDevice::CreatePlacedBuffer(const RhiPlacedBufferDesc& desc) -> Result<BufferHandle> {
    if (!impl_) {
        return Result<BufferHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->resourceManager_.CreatePlacedBuffer(desc);
}

auto VulkanDevice::CreatePlacedTexture(const RhiPlacedTextureDesc& desc) -> Result<TextureHandle> {
    if (!impl_) {
        return Result<TextureHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->resourceManager_.CreatePlacedTexture(desc);
}

void VulkanDevice::DestroyBuffer(BufferHandle handle) noexcept {
    if (impl_) {
        impl_->resourceManager_.DestroyBuffer(handle);
    }
}

auto VulkanDevice::GetBuffer(BufferHandle handle) -> Result<std::reference_wrapper<VulkanBuffer>> {
    if (!impl_) {
        return Result<std::reference_wrapper<VulkanBuffer>>::Err(ErrorCode::Unknown,
                                                                 "Device not initialized");
    }
    return impl_->resourceManager_.GetBuffer(handle);
}

// ── Shader module ────────────────────────────────────────────────

auto VulkanDevice::CreateShaderModule(const ShaderModuleDesc& desc) -> Result<ShaderHandle> {
    if (!impl_) {
        return Result<ShaderHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->pipelineManager_.CreateShaderModule(desc);
}

void VulkanDevice::DestroyShaderModule(ShaderHandle handle) noexcept {
    if (impl_) {
        impl_->pipelineManager_.DestroyShaderModule(handle);
    }
}

auto VulkanDevice::GetShaderModule(ShaderHandle handle)
    -> Result<std::reference_wrapper<VulkanShaderModule>> {
    if (!impl_) {
        return Result<std::reference_wrapper<VulkanShaderModule>>::Err(ErrorCode::Unknown,
                                                                       "Device not initialized");
    }
    return impl_->pipelineManager_.GetShaderModule(handle);
}

// ── Pipeline layout ──────────────────────────────────────────────

auto VulkanDevice::CreatePipelineLayout(const PipelineLayoutDesc& desc) -> Result<PipelineHandle> {
    if (!impl_) {
        return Result<PipelineHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->pipelineManager_.CreatePipelineLayout(desc);
}

void VulkanDevice::DestroyPipelineLayout(PipelineHandle handle) noexcept {
    if (impl_) {
        impl_->pipelineManager_.DestroyPipelineLayout(handle);
    }
}

auto VulkanDevice::GetPipelineLayout(PipelineHandle handle)
    -> Result<std::reference_wrapper<VulkanPipelineLayout>> {
    if (!impl_) {
        return Result<std::reference_wrapper<VulkanPipelineLayout>>::Err(ErrorCode::Unknown,
                                                                         "Device not initialized");
    }
    return impl_->pipelineManager_.GetPipelineLayout(handle);
}

// ── Graphics pipeline ─────────────────────────────────────────────

auto VulkanDevice::CreateGraphicsPipeline(const GraphicsPipelineDesc& desc)
    -> Result<PipelineHandle> {
    if (!impl_) {
        return Result<PipelineHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->pipelineManager_.CreateGraphicsPipeline(desc);
}

void VulkanDevice::DestroyGraphicsPipeline(PipelineHandle handle) noexcept {
    if (impl_) {
        impl_->pipelineManager_.DestroyGraphicsPipeline(handle);
    }
}

auto VulkanDevice::GetGraphicsPipeline(PipelineHandle handle)
    -> Result<std::reference_wrapper<VulkanGraphicsPipeline>> {
    if (!impl_) {
        return Result<std::reference_wrapper<VulkanGraphicsPipeline>>::Err(
            ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->pipelineManager_.GetGraphicsPipeline(handle);
}

// ── Buffer info / write / copy ──────────────────────────────────

auto VulkanDevice::GetBufferInfo(BufferHandle handle) const -> Result<BufferInfo> {
    if (!impl_) {
        return Result<BufferInfo>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->resourceManager_.GetBufferInfo(handle);
}

auto VulkanDevice::WriteBuffer(BufferHandle handle, std::uint64_t offset,
                               std::span<const std::byte> data) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->resourceManager_.WriteBuffer(handle, offset, data);
}

auto VulkanDevice::CopyBuffer(BufferHandle src, BufferHandle dst, std::uint64_t srcOffset,
                              std::uint64_t dstOffset, std::uint64_t size) -> Result<void> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, impl_->DeviceLostMessage("CopyBuffer"));
    }

    if (size == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "CopyBuffer: size must be > 0");
    }

    auto srcResult = GetBuffer(src);
    if (srcResult.IsErr()) {
        return Result<void>::Err(srcResult.GetError(),
                                 "CopyBuffer: " + std::string(srcResult.GetMessage()));
    }
    auto& srcBuffer = srcResult.Unwrap().get();
    auto srcInfoResult = GetBufferInfo(src);
    if (srcInfoResult.IsErr()) {
        return Result<void>::Err(srcInfoResult.GetError(),
                                 "CopyBuffer: " + std::string(srcInfoResult.GetMessage()));
    }
    const auto srcInfo = srcInfoResult.Unwrap();
    if (!HasAnyFlag(srcInfo.usage, BufferUsage::TransferSrc)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: src must have TransferSrc usage");
    }

    auto dstResult = GetBuffer(dst);
    if (dstResult.IsErr()) {
        return Result<void>::Err(dstResult.GetError(),
                                 "CopyBuffer: " + std::string(dstResult.GetMessage()));
    }
    auto& dstBuffer = dstResult.Unwrap().get();
    auto dstInfoResult = GetBufferInfo(dst);
    if (dstInfoResult.IsErr()) {
        return Result<void>::Err(dstInfoResult.GetError(),
                                 "CopyBuffer: " + std::string(dstInfoResult.GetMessage()));
    }
    const auto dstInfo = dstInfoResult.Unwrap();
    if (!HasAnyFlag(dstInfo.usage, BufferUsage::TransferDst)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: dst must have TransferDst usage");
    }

    // Bounds check.
    if (srcOffset > srcInfo.size || size > srcInfo.size - srcOffset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: src range exceeds buffer size");
    }
    if (dstOffset > dstInfo.size || size > dstInfo.size - dstOffset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: dst range exceeds buffer size");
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
        impl_->RecordVkFailure("vkAllocateCommandBuffers", result);
        return Result<void>::Err(
            VkResultToErrorCode(result),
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
        impl_->RecordVkFailure("vkBeginCommandBuffer", result);
        freeCommandBuffer();
        return Result<void>::Err(VkResultToErrorCode(result),
                                 BuildVkErrorMessage("vkBeginCommandBuffer (CopyBuffer)", result));
    }

    VkBufferCopy copyRegion{};
    copyRegion.srcOffset = srcOffset;
    copyRegion.dstOffset = dstOffset;
    copyRegion.size = size;
    vkCmdCopyBuffer(cmdBuf, srcBuffer.GetVkBuffer(), dstBuffer.GetVkBuffer(), 1, &copyRegion);

    result = vkEndCommandBuffer(cmdBuf);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkEndCommandBuffer", result);
        freeCommandBuffer();
        return Result<void>::Err(VkResultToErrorCode(result),
                                 BuildVkErrorMessage("vkEndCommandBuffer (CopyBuffer)", result));
    }

    // Submit and wait on the persistent fence (no semaphores — immediate synchronous copy).
    VkCommandBufferSubmitInfo cmdBufInfo{};
    cmdBufInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    cmdBufInfo.commandBuffer = cmdBuf;

    VkSubmitInfo2 submitInfo2{};
    submitInfo2.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submitInfo2.commandBufferInfoCount = 1;
    submitInfo2.pCommandBufferInfos = &cmdBufInfo;

    result = vkResetFences(impl_->device_, 1, &impl_->transientFence_);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkResetFences", result);
        freeCommandBuffer();
        return Result<void>::Err(VkResultToErrorCode(result),
                                 BuildVkErrorMessage("vkResetFences (CopyBuffer)", result));
    }

    result = vkQueueSubmit2(impl_->graphicsQueue_, 1, &submitInfo2, impl_->transientFence_);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkQueueSubmit2", result);
        freeCommandBuffer();
        return Result<void>::Err(VkResultToErrorCode(result),
                                 BuildVkErrorMessage("vkQueueSubmit2 (CopyBuffer)", result));
    }

    result = vkWaitForFences(impl_->device_, 1, &impl_->transientFence_, VK_TRUE, UINT64_MAX);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkWaitForFences", result);
        freeCommandBuffer();
        return Result<void>::Err(VkResultToErrorCode(result),
                                 BuildVkErrorMessage("vkWaitForFences (CopyBuffer)", result));
    }

    // Free the command buffer (pool survives for reuse).
    freeCommandBuffer();

    return Result<void>::Ok();
}

// ── CopyBufferToTexture ────────────────────────────────────────

auto VulkanDevice::CopyBufferToTexture(BufferHandle src, TextureHandle dst,
                                       const BufferTextureCopyRegion& region) -> Result<void> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("CopyBufferToTexture"));
    }

    // Validate region.
    auto regionResult = rhi::Validate(region);
    if (regionResult.IsErr()) {
        return regionResult;
    }

    // Validate src buffer.
    auto srcResult = GetBuffer(src);
    if (srcResult.IsErr()) {
        return Result<void>::Err(srcResult.GetError(),
                                 "CopyBufferToTexture: " + std::string(srcResult.GetMessage()));
    }
    auto& srcBuffer = srcResult.Unwrap().get();

    // Validate buffer has TransferSrc usage.
    auto srcInfo = GetBufferInfo(src);
    if (srcInfo.IsErr()) {
        return Result<void>::Err(srcInfo.GetError(),
                                 "CopyBufferToTexture: " + std::string(srcInfo.GetMessage()));
    }
    const auto srcBufferInfo = srcInfo.Unwrap();
    if (!HasAnyFlag(srcBufferInfo.usage, BufferUsage::TransferSrc)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: src buffer must have TransferSrc usage");
    }

    // Validate dst texture.
    auto dstResult = GetTexture(dst);
    if (dstResult.IsErr()) {
        return Result<void>::Err(dstResult.GetError(),
                                 "CopyBufferToTexture: " + std::string(dstResult.GetMessage()));
    }
    auto& dstTexture = dstResult.Unwrap().get();
    auto dstInfoResult = GetTextureInfo(dst);
    if (dstInfoResult.IsErr()) {
        return Result<void>::Err(dstInfoResult.GetError(),
                                 "CopyBufferToTexture: " + std::string(dstInfoResult.GetMessage()));
    }
    const auto dstInfo = dstInfoResult.Unwrap();
    if (!HasAnyFlag(dstInfo.usage, TextureUsage::TransferDst)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: dst texture must have TransferDst usage");
    }
    auto bppResult = TextureCopyBytesPerPixel(dstInfo.format);
    if (bppResult.IsErr()) {
        return Result<void>::Err(bppResult.GetError(), std::string(bppResult.GetMessage()));
    }
    const std::uint32_t bytesPerPixel = bppResult.Unwrap();

    if (region.subresource.mipLevel >= dstInfo.mipLevels) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: mipLevel exceeds texture mipLevels");
    }
    if (region.subresource.arrayLayer >= dstInfo.arrayLayers) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: arrayLayer exceeds texture arrayLayers");
    }

    // Bounds check: region must fit within texture.
    const std::uint32_t mipWidth = MipExtent(dstInfo.width, region.subresource.mipLevel);
    const std::uint32_t mipHeight = MipExtent(dstInfo.height, region.subresource.mipLevel);
    if (region.offsetX >= mipWidth || region.width > mipWidth - region.offsetX) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: region width exceeds texture bounds");
    }
    if (region.offsetY >= mipHeight || region.height > mipHeight - region.offsetY) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: region height exceeds texture bounds");
    }

    // Validate buffer size covers the copied rows, including explicit row length padding.
    const std::uint64_t rowLength =
        region.bufferRowLength == 0 ? region.width : region.bufferRowLength;
    const std::uint64_t requiredTexels =
        (static_cast<std::uint64_t>(region.height) - 1U) * rowLength + region.width;
    const std::uint64_t requiredSize = requiredTexels * bytesPerPixel;
    if (region.bufferOffset + requiredSize < region.bufferOffset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: bufferOffset + size overflow");
    }
    if (region.bufferOffset > srcBufferInfo.size ||
        requiredSize > srcBufferInfo.size - region.bufferOffset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: source range exceeds buffer size");
    }

    auto oldLayoutResult = GetTextureLayout(dst);
    if (oldLayoutResult.IsErr()) {
        return Result<void>::Err(oldLayoutResult.GetError(),
                                 "CopyBufferToTexture: " +
                                     std::string(oldLayoutResult.GetMessage()));
    }
    const VkImageLayout oldLayout = oldLayoutResult.Unwrap();

    // Ensure transient resources.
    auto transientResult = impl_->EnsureTransientResources();
    if (transientResult.IsErr()) {
        return transientResult;
    }

    // Allocate transient command buffer.
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = impl_->transientCommandPool_;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = 1;

    VkCommandBuffer cmdBuf = VK_NULL_HANDLE;
    VkResult result = vkAllocateCommandBuffers(impl_->device_, &allocInfo, &cmdBuf);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkAllocateCommandBuffers", result);
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkAllocateCommandBuffers (CopyBufferToTexture)", result));
    }

    auto freeCommandBuffer = [&]() noexcept {
        if (cmdBuf != VK_NULL_HANDLE) {
            vkFreeCommandBuffers(impl_->device_, impl_->transientCommandPool_, 1, &cmdBuf);
            cmdBuf = VK_NULL_HANDLE;
        }
    };

    // Begin recording.
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    result = vkBeginCommandBuffer(cmdBuf, &beginInfo);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkBeginCommandBuffer", result);
        freeCommandBuffer();
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkBeginCommandBuffer (CopyBufferToTexture)", result));
    }

    // Barrier 1: current layout → TRANSFER_DST_OPTIMAL.
    // src stage/access are derived from the real tracked oldLayout via the shared layout helpers
    // (same discipline as CopyTextureToBuffer), not hardcoded — correct for any tracked layout,
    // not only SHADER_READ_ONLY. For UNDEFINED the helpers yield NONE/NONE (no prior writes).
    const VkPipelineStageFlags2 srcStage2 = PipelineStageForLayout2(oldLayout);
    const VkAccessFlags2 srcAccess2 = AccessMaskForLayout2(oldLayout);
    {
        const VkImageSubresourceRange allSubresources = ImageSubresourceRange(
            VK_IMAGE_ASPECT_COLOR_BIT, 0, dstInfo.mipLevels, 0, dstInfo.arrayLayers);
        const VkImageMemoryBarrier2 barrier = MakeImageBarrier2(
            dstTexture.GetVkImage(), oldLayout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, srcStage2,
            srcAccess2, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            allSubresources);
        CmdImageBarrier2(cmdBuf, barrier);
    }

    // Copy buffer to image.
    {
        VkBufferImageCopy copyRegion{};
        copyRegion.bufferOffset = region.bufferOffset;
        copyRegion.bufferRowLength = region.bufferRowLength;
        copyRegion.bufferImageHeight = region.bufferImageHeight;
        copyRegion.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copyRegion.imageSubresource.mipLevel = region.subresource.mipLevel;
        copyRegion.imageSubresource.baseArrayLayer = region.subresource.arrayLayer;
        copyRegion.imageSubresource.layerCount = 1;
        copyRegion.imageOffset.x = static_cast<std::int32_t>(region.offsetX);
        copyRegion.imageOffset.y = static_cast<std::int32_t>(region.offsetY);
        copyRegion.imageOffset.z = static_cast<std::int32_t>(region.offsetZ);
        copyRegion.imageExtent.width = region.width;
        copyRegion.imageExtent.height = region.height;
        copyRegion.imageExtent.depth = region.depth;

        vkCmdCopyBufferToImage(cmdBuf, srcBuffer.GetVkBuffer(), dstTexture.GetVkImage(),
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copyRegion);
    }

    // Barrier 2: TRANSFER_DST_OPTIMAL → final layout.
    // Deliberate upload contract (single source of truth): CopyBufferToTexture is a content
    // mutation whose only consumers (gpu_resource_bridge texture upload, imgui font atlas) follow
    // create → upload → sample, so the texture ends sampleable in SHADER_READ_ONLY_OPTIMAL.
    // Unlike CopyTextureToBuffer (a read-only op that restores oldLayout), restoring oldLayout here
    // would be wrong: a freshly created texture's oldLayout is UNDEFINED, which is not sampleable.
    // dst stage/access are derived from the chosen final layout via the shared helper, not
    // hardcoded. When a caller needs a different post-upload layout (e.g. upload into a
    // color/storage texture), promote this to a caller-driven final state then — not before
    // (YAGNI).
    constexpr VkImageLayout kUploadFinalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    {
        const VkImageSubresourceRange allSubresources = ImageSubresourceRange(
            VK_IMAGE_ASPECT_COLOR_BIT, 0, dstInfo.mipLevels, 0, dstInfo.arrayLayers);
        const VkImageMemoryBarrier2 barrier = MakeImageBarrier2(
            dstTexture.GetVkImage(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, kUploadFinalLayout,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            PipelineStageForLayout2(kUploadFinalLayout), AccessMaskForLayout2(kUploadFinalLayout),
            allSubresources);
        CmdImageBarrier2(cmdBuf, barrier);
    }

    result = vkEndCommandBuffer(cmdBuf);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkEndCommandBuffer", result);
        freeCommandBuffer();
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkEndCommandBuffer (CopyBufferToTexture)", result));
    }

    // Submit and wait (no semaphores — immediate synchronous copy).
    VkCommandBufferSubmitInfo cmdBufInfo2{};
    cmdBufInfo2.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    cmdBufInfo2.commandBuffer = cmdBuf;

    VkSubmitInfo2 submitInfo2{};
    submitInfo2.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submitInfo2.commandBufferInfoCount = 1;
    submitInfo2.pCommandBufferInfos = &cmdBufInfo2;

    result = vkResetFences(impl_->device_, 1, &impl_->transientFence_);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkResetFences", result);
        freeCommandBuffer();
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkResetFences (CopyBufferToTexture)", result));
    }

    result = vkQueueSubmit2(impl_->graphicsQueue_, 1, &submitInfo2, impl_->transientFence_);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkQueueSubmit2", result);
        freeCommandBuffer();
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkQueueSubmit2 (CopyBufferToTexture)", result));
    }

    result = vkWaitForFences(impl_->device_, 1, &impl_->transientFence_, VK_TRUE, UINT64_MAX);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkWaitForFences", result);
        freeCommandBuffer();
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkWaitForFences (CopyBufferToTexture)", result));
    }

    SetTextureLayout(dst, kUploadFinalLayout);
    freeCommandBuffer();

    return Result<void>::Ok();
}

// ── ReadBuffer / CopyTextureToBuffer ───────────────────────────────

// v0: synchronous submit+wait readback. Tooling / validation / offline path only — NOT for
// per-frame readback (see spec D4). Async readback ring is a future optimization.
auto VulkanDevice::ReadBuffer(BufferHandle handle, std::uint64_t offset, std::span<std::byte> dst)
    -> Result<void> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, impl_->DeviceLostMessage("ReadBuffer"));
    }

    if (dst.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "ReadBuffer: empty destination span");
    }

    auto bufferResult = GetBuffer(handle);
    if (bufferResult.IsErr()) {
        return Result<void>::Err(bufferResult.GetError(),
                                 "ReadBuffer: " + std::string(bufferResult.GetMessage()));
    }
    auto& buffer = bufferResult.Unwrap().get();
    auto bufferInfoResult = GetBufferInfo(handle);
    if (bufferInfoResult.IsErr()) {
        return Result<void>::Err(bufferInfoResult.GetError(),
                                 "ReadBuffer: " + std::string(bufferInfoResult.GetMessage()));
    }
    const auto bufferInfo = bufferInfoResult.Unwrap();

    // Readback requires a CPU-visible buffer optimized for GPU->CPU transfer.
    if (bufferInfo.memoryUsage != MemoryUsage::GpuToCpu) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ReadBuffer: buffer must be MemoryUsage::GpuToCpu");
    }

    // Overflow check.
    if (offset + dst.size() < offset) {
        return Result<void>::Err(ErrorCode::InvalidData, "ReadBuffer: offset + size overflow");
    }
    // Bounds check.
    if (offset + dst.size() > bufferInfo.size) {
        return Result<void>::Err(ErrorCode::InvalidData, "ReadBuffer: read exceeds buffer size");
    }

    // ReadBuffer is a validation/offline contract, not a hot path. Wait for submitted GPU work so
    // GPU writes into a readback buffer are complete before the CPU maps it.
    const VkResult waitResult = vkDeviceWaitIdle(impl_->device_);
    if (waitResult != VK_SUCCESS) {
        impl_->RecordVkFailure("vkDeviceWaitIdle", waitResult);
        return Result<void>::Err(VkResultToErrorCode(waitResult),
                                 BuildVkErrorMessage("vkDeviceWaitIdle (ReadBuffer)", waitResult));
    }
    impl_->frameExecutor_.MarkDeviceIdleAfterExternalWait();

    // GpuToCpu memory is HOST_VISIBLE | HOST_COHERENT (see MemoryPropertyFlagsForDomain), so the
    // mapped contents are visible without an explicit vkInvalidateMappedMemoryRanges.
    auto mapResult = buffer.Map();
    if (mapResult.IsErr()) {
        return Result<void>::Err(mapResult.GetError(),
                                 "ReadBuffer: " + std::string(mapResult.GetMessage()));
    }

    const auto* mappedPtr = static_cast<const std::byte*>(mapResult.Unwrap()) + offset;
    std::memcpy(dst.data(), mappedPtr, dst.size());
    buffer.Unmap();

    return Result<void>::Ok();
}

// v0: synchronous submit+wait. Tooling / validation path only — NOT per-frame (see spec D4).
// Tightly-packed only — no row padding in v0 (see spec D6): the row stride is width *
// bytesPerPixel.
auto VulkanDevice::CopyTextureToBuffer(TextureHandle src, BufferHandle dst,
                                       const BufferTextureCopyRegion& region) -> Result<void> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("CopyTextureToBuffer"));
    }

    // Validate region.
    auto regionResult = rhi::Validate(region);
    if (regionResult.IsErr()) {
        return regionResult;
    }

    // D6: v0 readback row layout is tightly-packed. Reject any padded buffer row/image layout so
    // golden byte comparisons never silently depend on an implicit stride assumption.
    if (region.bufferRowLength != 0 && region.bufferRowLength != region.width) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureToBuffer: v0 tightly-packed only — bufferRowLength must be 0 or == width");
    }
    if (region.bufferImageHeight != 0 && region.bufferImageHeight != region.height) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureToBuffer: v0 tightly-packed only — bufferImageHeight must be 0 or == "
            "height");
    }

    // Validate src texture.
    auto srcResult = GetTexture(src);
    if (srcResult.IsErr()) {
        return Result<void>::Err(srcResult.GetError(),
                                 "CopyTextureToBuffer: " + std::string(srcResult.GetMessage()));
    }
    auto& srcTexture = srcResult.Unwrap().get();
    auto srcInfoResult = GetTextureInfo(src);
    if (srcInfoResult.IsErr()) {
        return Result<void>::Err(srcInfoResult.GetError(),
                                 "CopyTextureToBuffer: " + std::string(srcInfoResult.GetMessage()));
    }
    const auto srcInfo = srcInfoResult.Unwrap();
    if (!HasAnyFlag(srcInfo.usage, TextureUsage::TransferSrc)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: src texture must have TransferSrc usage");
    }

    // Only color formats supported by readback v0: RGBA8/BGRA8, RGBA16F, R16G16F. Depth/stencil
    // and compressed formats use a different aspect mask / layout and are an explicit follow-up
    // gap.
    const auto bytesPerPixelResult = ReadbackBytesPerPixel(srcInfo.format);
    if (bytesPerPixelResult.IsErr()) {
        return Result<void>::Err(bytesPerPixelResult.GetError(),
                                 std::string(bytesPerPixelResult.GetMessage()));
    }
    const std::uint32_t bytesPerPixel = bytesPerPixelResult.Unwrap();

    // Validate dst buffer.
    auto dstResult = GetBuffer(dst);
    if (dstResult.IsErr()) {
        return Result<void>::Err(dstResult.GetError(),
                                 "CopyTextureToBuffer: " + std::string(dstResult.GetMessage()));
    }
    auto& dstBuffer = dstResult.Unwrap().get();

    auto dstInfo = GetBufferInfo(dst);
    if (dstInfo.IsErr()) {
        return Result<void>::Err(dstInfo.GetError(),
                                 "CopyTextureToBuffer: " + std::string(dstInfo.GetMessage()));
    }
    const auto dstBufferInfo = dstInfo.Unwrap();
    if (!HasAnyFlag(dstBufferInfo.usage, BufferUsage::TransferDst)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: dst buffer must have TransferDst usage");
    }

    // Subresource / region bounds against the source texture.
    if (region.subresource.mipLevel >= srcInfo.mipLevels) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: mipLevel exceeds texture mipLevels");
    }
    if (region.subresource.arrayLayer >= srcInfo.arrayLayers) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: arrayLayer exceeds texture arrayLayers");
    }
    const std::uint32_t mipWidth = MipExtent(srcInfo.width, region.subresource.mipLevel);
    const std::uint32_t mipHeight = MipExtent(srcInfo.height, region.subresource.mipLevel);
    if (region.offsetX >= mipWidth || region.width > mipWidth - region.offsetX) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: region width exceeds texture bounds");
    }
    if (region.offsetY >= mipHeight || region.height > mipHeight - region.offsetY) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: region height exceeds texture bounds");
    }

    // Tightly-packed byte size (D6): row stride == width * bytesPerPixel, no row padding.
    const std::uint64_t rowStride =
        static_cast<std::uint64_t>(region.width) * static_cast<std::uint64_t>(bytesPerPixel);
    const std::uint64_t requiredSize = rowStride * static_cast<std::uint64_t>(region.height);
    if (region.bufferOffset + requiredSize < region.bufferOffset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: bufferOffset + size overflow");
    }
    if (region.bufferOffset > dstBufferInfo.size ||
        requiredSize > dstBufferInfo.size - region.bufferOffset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: destination range exceeds buffer size");
    }

    // D5: snapshot the real current layout; we must restore it after the copy and must NOT
    // hardcode a transition back to SHADER_READ_ONLY_OPTIMAL.
    auto oldLayoutResult = GetTextureLayout(src);
    if (oldLayoutResult.IsErr()) {
        return Result<void>::Err(oldLayoutResult.GetError(),
                                 "CopyTextureToBuffer: " +
                                     std::string(oldLayoutResult.GetMessage()));
    }
    const VkImageLayout oldLayout = oldLayoutResult.Unwrap();
    if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureToBuffer: source texture layout is UNDEFINED — nothing to read back");
    }

    // Ensure transient resources.
    auto transientResult = impl_->EnsureTransientResources();
    if (transientResult.IsErr()) {
        return transientResult;
    }

    // Allocate transient command buffer.
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = impl_->transientCommandPool_;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = 1;

    VkCommandBuffer cmdBuf = VK_NULL_HANDLE;
    VkResult result = vkAllocateCommandBuffers(impl_->device_, &allocInfo, &cmdBuf);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkAllocateCommandBuffers", result);
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkAllocateCommandBuffers (CopyTextureToBuffer)", result));
    }

    auto freeCommandBuffer = [&]() noexcept {
        if (cmdBuf != VK_NULL_HANDLE) {
            vkFreeCommandBuffers(impl_->device_, impl_->transientCommandPool_, 1, &cmdBuf);
            cmdBuf = VK_NULL_HANDLE;
        }
    };

    // Begin recording.
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    result = vkBeginCommandBuffer(cmdBuf, &beginInfo);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkBeginCommandBuffer", result);
        freeCommandBuffer();
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkBeginCommandBuffer (CopyTextureToBuffer)", result));
    }

    const VkImageSubresourceRange allSubresources = ImageSubresourceRange(
        VK_IMAGE_ASPECT_COLOR_BIT, 0, srcInfo.mipLevels, 0, srcInfo.arrayLayers);

    // Barrier 1: oldLayout → TRANSFER_SRC_OPTIMAL. src stage/access are derived from the real
    // old layout via the Sync2 helpers — never a hardcoded default (spec D5).
    {
        const VkImageMemoryBarrier2 barrier = MakeImageBarrier2(
            srcTexture.GetVkImage(), oldLayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            PipelineStageForLayout2(oldLayout), AccessMaskForLayout2(oldLayout),
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, allSubresources);
        CmdImageBarrier2(cmdBuf, barrier);
    }

    // Copy image to buffer. bufferRowLength/bufferImageHeight stay 0 (tightly packed, D6).
    {
        VkBufferImageCopy copyRegion{};
        copyRegion.bufferOffset = region.bufferOffset;
        copyRegion.bufferRowLength = 0;
        copyRegion.bufferImageHeight = 0;
        copyRegion.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copyRegion.imageSubresource.mipLevel = region.subresource.mipLevel;
        copyRegion.imageSubresource.baseArrayLayer = region.subresource.arrayLayer;
        copyRegion.imageSubresource.layerCount = 1;
        copyRegion.imageOffset.x = static_cast<std::int32_t>(region.offsetX);
        copyRegion.imageOffset.y = static_cast<std::int32_t>(region.offsetY);
        copyRegion.imageOffset.z = static_cast<std::int32_t>(region.offsetZ);
        copyRegion.imageExtent.width = region.width;
        copyRegion.imageExtent.height = region.height;
        copyRegion.imageExtent.depth = region.depth;

        vkCmdCopyImageToBuffer(cmdBuf, srcTexture.GetVkImage(),
                               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dstBuffer.GetVkBuffer(), 1,
                               &copyRegion);
    }

    // Barrier 2: TRANSFER_SRC_OPTIMAL → oldLayout (true restore, spec D5). dst stage/access are
    // derived from the real old layout — the tracking layout stays unchanged below.
    {
        const VkImageMemoryBarrier2 barrier = MakeImageBarrier2(
            srcTexture.GetVkImage(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, oldLayout,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
            PipelineStageForLayout2(oldLayout), AccessMaskForLayout2(oldLayout), allSubresources);
        CmdImageBarrier2(cmdBuf, barrier);
    }

    result = vkEndCommandBuffer(cmdBuf);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkEndCommandBuffer", result);
        freeCommandBuffer();
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkEndCommandBuffer (CopyTextureToBuffer)", result));
    }

    // Submit and wait (no semaphores — immediate synchronous copy).
    VkCommandBufferSubmitInfo cmdBufInfo{};
    cmdBufInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    cmdBufInfo.commandBuffer = cmdBuf;

    VkSubmitInfo2 submitInfo2{};
    submitInfo2.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submitInfo2.commandBufferInfoCount = 1;
    submitInfo2.pCommandBufferInfos = &cmdBufInfo;

    result = vkResetFences(impl_->device_, 1, &impl_->transientFence_);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkResetFences", result);
        freeCommandBuffer();
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkResetFences (CopyTextureToBuffer)", result));
    }

    result = vkQueueSubmit2(impl_->graphicsQueue_, 1, &submitInfo2, impl_->transientFence_);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkQueueSubmit2", result);
        freeCommandBuffer();
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkQueueSubmit2 (CopyTextureToBuffer)", result));
    }

    result = vkWaitForFences(impl_->device_, 1, &impl_->transientFence_, VK_TRUE, UINT64_MAX);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkWaitForFences", result);
        freeCommandBuffer();
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkWaitForFences (CopyTextureToBuffer)", result));
    }

    // D5: tracking layout is restored to its real prior value — it never changed from the
    // caller's perspective. Do NOT assign SHADER_READ_ONLY_OPTIMAL here.
    freeCommandBuffer();

    return Result<void>::Ok();
}

// ── Texture ──────────────────────────────────────────────────────

auto VulkanDevice::CreateTexture(const TextureDesc& desc) -> Result<TextureHandle> {
    if (!impl_) {
        return Result<TextureHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->resourceManager_.CreateTexture(desc);
}

void VulkanDevice::DestroyTexture(TextureHandle handle) noexcept {
    if (impl_) {
        impl_->resourceManager_.DestroyTexture(handle);
    }
}

auto VulkanDevice::GetTextureInfo(TextureHandle handle) const -> Result<TextureInfo> {
    if (!impl_) {
        return Result<TextureInfo>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->resourceManager_.GetTextureInfo(handle);
}

auto VulkanDevice::CreateAccelerationStructure(const AccelerationStructureDesc& desc)
    -> Result<AccelerationStructureHandle> {
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<AccelerationStructureHandle>::Err(validation.GetError(),
                                                        std::string(validation.GetMessage()));
    }
    return Result<AccelerationStructureHandle>::Err(
        ErrorCode::InvalidData,
        "Vulkan CreateAccelerationStructure is unsupported in RF-11 Phase 1; acceleration "
        "structure resource ownership is not wired");
}

void VulkanDevice::DestroyAccelerationStructure(AccelerationStructureHandle /*handle*/) noexcept {}

auto VulkanDevice::GetAccelerationStructureInfo(AccelerationStructureHandle /*handle*/) const
    -> Result<AccelerationStructureInfo> {
    return Result<AccelerationStructureInfo>::Err(
        ErrorCode::InvalidData,
        "Vulkan GetAccelerationStructureInfo is unsupported in RF-11 Phase 1; acceleration "
        "structure resource ownership is not wired");
}

auto VulkanDevice::GetTexture(TextureHandle handle)
    -> Result<std::reference_wrapper<VulkanTexture>> {
    if (!impl_) {
        return Result<std::reference_wrapper<VulkanTexture>>::Err(ErrorCode::Unknown,
                                                                  "Device not initialized");
    }
    return impl_->resourceManager_.GetTexture(handle);
}

auto VulkanDevice::GetTextureLayout(TextureHandle handle) const -> Result<VkImageLayout> {
    if (!impl_) {
        return Result<VkImageLayout>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->resourceManager_.GetTextureLayout(handle);
}

void VulkanDevice::SetTextureLayout(TextureHandle handle, VkImageLayout layout) noexcept {
    if (impl_) {
        impl_->resourceManager_.SetTextureLayout(handle, layout);
    }
}

// ── Sampler ──────────────────────────────────────────────────────

auto VulkanDevice::CreateSampler(const SamplerDesc& desc) -> Result<SamplerHandle> {
    if (!impl_) {
        return Result<SamplerHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->resourceManager_.CreateSampler(desc);
}

void VulkanDevice::DestroySampler(SamplerHandle handle) noexcept {
    if (impl_) {
        impl_->resourceManager_.DestroySampler(handle);
    }
}

auto VulkanDevice::GetSampler(SamplerHandle handle)
    -> Result<std::reference_wrapper<VulkanSampler>> {
    if (!impl_) {
        return Result<std::reference_wrapper<VulkanSampler>>::Err(ErrorCode::Unknown,
                                                                  "Device not initialized");
    }
    return impl_->resourceManager_.GetSampler(handle);
}

// ── Bind group layout ────────────────────────────────────────────

auto VulkanDevice::CreateBindGroupLayout(const BindGroupLayoutDesc& desc)
    -> Result<BindGroupLayoutHandle> {
    if (!impl_) {
        return Result<BindGroupLayoutHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->descriptorBinder_.CreateBindGroupLayout(desc);
}

void VulkanDevice::DestroyBindGroupLayout(BindGroupLayoutHandle handle) noexcept {
    if (impl_) {
        impl_->descriptorBinder_.DestroyBindGroupLayout(handle);
    }
}

auto VulkanDevice::GetDescriptorLayout(BindGroupLayoutHandle handle)
    -> Result<std::reference_wrapper<VulkanDescriptorLayout>> {
    if (!impl_) {
        return Result<std::reference_wrapper<VulkanDescriptorLayout>>::Err(
            ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->descriptorBinder_.GetDescriptorLayout(handle);
}

// ── Bind group allocation ─────────────────────────────────────

auto VulkanDevice::AllocateBindGroup(BindGroupLayoutHandle layout) -> Result<BindGroupHandle> {
    if (!impl_) {
        return Result<BindGroupHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->descriptorBinder_.AllocateBindGroup(layout);
}

void VulkanDevice::FreeBindGroup(BindGroupHandle set) noexcept {
    if (impl_) {
        impl_->descriptorBinder_.FreeBindGroup(set);
    }
}

auto VulkanDevice::GetDescriptorSet(BindGroupHandle handle) -> Result<VkDescriptorSet> {
    if (!impl_) {
        return Result<VkDescriptorSet>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->descriptorBinder_.GetDescriptorSet(handle);
}

auto VulkanDevice::ValidateBindGroupBinding(std::uint32_t groupIndex, PipelineHandle pipelineLayout,
                                            BindGroupHandle bindGroup) -> Result<VkDescriptorSet> {
    if (!impl_) {
        return Result<VkDescriptorSet>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    auto slotsResult = impl_->pipelineManager_.GetPipelineLayoutBindGroupLayouts(pipelineLayout);
    if (slotsResult.IsErr()) {
        return Result<VkDescriptorSet>::Err(slotsResult.GetError(),
                                            std::string(slotsResult.GetMessage()));
    }
    return impl_->descriptorBinder_.ValidateBindGroupBinding(groupIndex, slotsResult.Unwrap().get(),
                                                             bindGroup);
}

// ── UpdateBindGroup ───────────────────────────────────────────

auto VulkanDevice::UpdateBindGroup(std::span<const BindGroupWrite> writes) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->descriptorBinder_.UpdateBindGroup(writes);
}

} // namespace duct::rhi::vulkan
