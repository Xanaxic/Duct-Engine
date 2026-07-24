#include "vk_device_internal.h"

#include "vk_buffer.h"
#include "vk_command_list.h"
#include "vk_common.h"
#include "vk_copy_service.h"
#include "vk_descriptor_binder.h"
#include "vk_frame.h"
#include "vk_frame_executor.h"
#include "vk_instance.h"
#include "vk_physical_device.h"
#include "vk_pipeline_manager.h"
#include "vk_resource_manager.h"
#include "vk_sampler.h"
#include "vk_swapchain.h"
#include "vk_swapchain_status.h"
#include "vk_texture.h"

#include "engine/core/log/log.h"
#include "engine/platform/vulkan_surface.h"
#include "engine/rendering/rhi/presentation_target_registry_internal.h"
#include "engine/rendering/rhi/presentation_target_retirement_internal.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <functional>
#include <limits>
#include <new>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::rhi::vulkan {

using namespace device_detail;

VulkanDevice::Impl::~Impl() {
    Destroy();
}

void VulkanDevice::Impl::Destroy() noexcept {
    if (device_ != VK_NULL_HANDLE) {
        const VkResult waitResult = vkDeviceWaitIdle(device_);
        RecordVkFailure("vkDeviceWaitIdle", waitResult);
        if (presentQueue_ != VK_NULL_HANDLE) {
            const VkResult presentWaitResult = vkQueueWaitIdle(presentQueue_);
            RecordVkFailure("vkQueueWaitIdle(presentation shutdown)", presentWaitResult);
        }
    }

    frameExecutor_.Shutdown();

    copyService_.Shutdown();
    pipelineManager_.Shutdown();
    descriptorBinder_.Shutdown();
    resourceManager_.Shutdown();

    for (auto& record : presentationTargets_) {
        if (record.activeGeneration != nullptr) {
            DestroyPresentFences(*record.activeGeneration);
            record.activeGeneration.reset();
        }
        if (record.surface != VK_NULL_HANDLE && instance_.Get() != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(instance_.Get(), record.surface, nullptr);
            record.surface = VK_NULL_HANDLE;
        }
    }
    for (auto& record : retiredGenerationRecords_) {
        if (record.generation != nullptr) {
            DestroyPresentFences(*record.generation);
            record.generation.reset();
        }
    }
    retiredGenerationRecords_.clear();
    presentationTargets_.clear();

    if (device_ != VK_NULL_HANDLE) {
        vkDestroyDevice(device_, nullptr);
        device_ = VK_NULL_HANDLE;
    }

    if (bootstrapSurface_ != VK_NULL_HANDLE && instance_.Get() != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(instance_.Get(), bootstrapSurface_, nullptr);
        bootstrapSurface_ = VK_NULL_HANDLE;
    }
}

void VulkanDevice::Impl::RecordDeviceLost(std::string message) {
    if (deviceLostObservers_.HasDeviceLost()) {
        return;
    }
    DUCT_LOG_ERROR(log::Category{"Vulkan"}, "%s", message.c_str());
    deviceLostObservers_.NotifyOnce(DeviceLostInfo{
        .error = ErrorCode::DeviceLost,
        .message = std::move(message),
    });
}

void VulkanDevice::Impl::RecordVkFailure(const char* operation, VkResult result) {
    if (result == VK_ERROR_DEVICE_LOST) {
        RecordDeviceLost(BuildVkErrorMessage(operation, result));
    }
}

auto VulkanDevice::Impl::DeviceLostMessage(const char* operation) const -> std::string {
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

auto VulkanDevice::GetValidationDiagnostics() const noexcept -> RhiValidationDiagnosticsHandle {
    return impl_ ? impl_->instance_.GetValidationDiagnostics() : RhiValidationDiagnosticsHandle{};
}

bool VulkanDevice::IsDeviceLost() const noexcept {
    return impl_ && impl_->deviceLostObservers_.HasDeviceLost();
}

auto VulkanDevice::RegisterDeviceLostObserver(DeviceLostObserverCallback callback)
    -> Result<DeviceLostObserverId> {
    if (!impl_) {
        return Result<DeviceLostObserverId>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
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
                          const platform::Window& window) -> Result<RHIDeviceCreateResult> {

    auto impl = std::make_unique<Impl>();
    std::uint32_t requestedFramesInFlight = config.maxFramesInFlight;
    if (requestedFramesInFlight == 0) {
        requestedFramesInFlight = 1;
    }
    impl->maxFramesInFlight_ = requestedFramesInFlight;

    // ── Get surface extensions from platform ────────────────────
    auto surfaceExtensions = platform::GetRequiredVulkanInstanceExtensions(window);
    bool surfaceMaintenanceEnabled = false;
#if defined(VK_EXT_surface_maintenance1)
    auto surfaceMaintenanceSupport =
        VulkanInstanceExtensionSupported(VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
    auto surfaceCapabilities2Support =
        VulkanInstanceExtensionSupported(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
    if (surfaceMaintenanceSupport.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(surfaceMaintenanceSupport).TakeError());
    }
    if (surfaceCapabilities2Support.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(
            std::move(surfaceCapabilities2Support).TakeError());
    }
    surfaceMaintenanceEnabled =
        surfaceMaintenanceSupport.Unwrap() && surfaceCapabilities2Support.Unwrap();
    if (surfaceMaintenanceEnabled) {
        const auto addExtension = [&surfaceExtensions](const char* extension) {
            if (std::find_if(surfaceExtensions.begin(), surfaceExtensions.end(),
                             [extension](const char* item) {
                                 return std::strcmp(item, extension) == 0;
                             }) == surfaceExtensions.end()) {
                surfaceExtensions.push_back(extension);
            }
        };
        addExtension(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
        addExtension(VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
    }
#endif

    // ── Create Vulkan instance ─────────────────────────────────
    auto instanceResult = VulkanInstance::Create("Duct Engine", config.validationPolicy,
                                                 config.enableDebugLabels, surfaceExtensions);

    if (instanceResult.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(instanceResult).TakeError());
    }
    impl->instance_ = std::move(instanceResult).Unwrap();

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Vulkan instance created");

    // ── Create surface ──────────────────────────────────────────
    auto surfaceResult = platform::CreateVulkanSurface(impl->instance_.Get(), window);
    if (surfaceResult.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(surfaceResult).TakeError());
    }
    impl->bootstrapSurface_ = surfaceResult.Unwrap();
    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Vulkan surface created");

    // ── Select physical device ──────────────────────────────────
    auto physicalDeviceResult =
        SelectPhysicalDevice(impl->instance_.Get(), impl->bootstrapSurface_, adapter);
    if (physicalDeviceResult.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(physicalDeviceResult).TakeError());
    }
    const auto& physicalInfo = physicalDeviceResult.Unwrap();
    impl->physicalDevice_ = physicalInfo.device;
    impl->graphicsQueueFamily_ = physicalInfo.graphicsQueueFamily;
    impl->presentQueueFamily_ = physicalInfo.presentQueueFamily;
    impl->preferredDepthFormat_ = physicalInfo.preferredDepthFormat;
    auto memoryBudgetSupport = detail::VulkanDeviceExtensionSupported(
        impl->physicalDevice_, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    if (memoryBudgetSupport.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(
            std::move(memoryBudgetSupport)
                .TakeError()
                .WithContext("probing VK_EXT_memory_budget support"));
    }
    const bool supportsMemoryBudget = memoryBudgetSupport.Unwrap();
    bool supportsPresentFences = false;
#if defined(VK_EXT_swapchain_maintenance1)
    auto presentMaintenanceSupport = detail::VulkanDeviceExtensionSupported(
        impl->physicalDevice_, VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);
    if (presentMaintenanceSupport.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(
            std::move(presentMaintenanceSupport)
                .TakeError()
                .WithContext("probing VK_EXT_swapchain_maintenance1 support"));
    }
    VkPhysicalDeviceSwapchainMaintenance1FeaturesEXT supportedPresentMaintenance{};
    supportedPresentMaintenance.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_EXT;
    VkPhysicalDeviceFeatures2 supportedFeatures{};
    supportedFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    supportedFeatures.pNext =
        presentMaintenanceSupport.Unwrap() ? &supportedPresentMaintenance : nullptr;
    vkGetPhysicalDeviceFeatures2(impl->physicalDevice_, &supportedFeatures);
    supportsPresentFences = surfaceMaintenanceEnabled && presentMaintenanceSupport.Unwrap() &&
                            supportedPresentMaintenance.swapchainMaintenance1 == VK_TRUE;
#endif
    impl->presentFenceEnabled_ = supportsPresentFences;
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

#if defined(VK_EXT_swapchain_maintenance1)
    VkPhysicalDeviceSwapchainMaintenance1FeaturesEXT enabledPresentMaintenance{};
    enabledPresentMaintenance.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_EXT;
    enabledPresentMaintenance.swapchainMaintenance1 = supportsPresentFences ? VK_TRUE : VK_FALSE;
    enabledPresentMaintenance.pNext = &vulkan12Feature;
#endif

    VkDeviceCreateInfo deviceCreateInfo{};
    deviceCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    deviceCreateInfo.pNext = &vulkan12Feature;
#if defined(VK_EXT_swapchain_maintenance1)
    if (supportsPresentFences) {
        deviceCreateInfo.pNext = &enabledPresentMaintenance;
    }
#endif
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
#if defined(VK_EXT_swapchain_maintenance1)
    if (supportsPresentFences) {
        deviceExtensions.push_back(VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);
    }
#endif

    deviceCreateInfo.enabledExtensionCount = static_cast<std::uint32_t>(deviceExtensions.size());
    deviceCreateInfo.ppEnabledExtensionNames = deviceExtensions.data();

    VkDevice logicalDevice = VK_NULL_HANDLE;
    const VkResult deviceResult =
        vkCreateDevice(impl->physicalDevice_, &deviceCreateInfo, nullptr, &logicalDevice);
    if (deviceResult != VK_SUCCESS) {
        return Result<RHIDeviceCreateResult>::Err(
            ErrorCode::PipelineCreationFailed, BuildVkErrorMessage("vkCreateDevice", deviceResult),
            duct::ErrorSubsystem::Rendering);
    }
    impl->device_ = logicalDevice;
    auto* implRaw = impl.get();
    auto resourceManagerInit = impl->resourceManager_.Init(VulkanResourceManagerInitInfo{
        .device = impl->device_,
        .physicalDevice = impl->physicalDevice_,
        .backingBlockAlignment = impl->featureProfile_.limits.backingBlockAlignment,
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
        return Result<RHIDeviceCreateResult>::Err(std::move(resourceManagerInit).TakeError());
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
        return Result<RHIDeviceCreateResult>::Err(std::move(descriptorBinderInit).TakeError());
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
        return Result<RHIDeviceCreateResult>::Err(std::move(pipelineManagerInit).TakeError());
    }

    // ── Get queues ──────────────────────────────────────────────
    vkGetDeviceQueue(impl->device_, impl->graphicsQueueFamily_, 0, &impl->graphicsQueue_);
    vkGetDeviceQueue(impl->device_, impl->presentQueueFamily_, 0, &impl->presentQueue_);

    auto copyServiceInit = impl->copyService_.Init(VulkanCopyServiceInitInfo{
        .device = impl->device_,
        .graphicsQueue = impl->graphicsQueue_,
        .graphicsQueueFamily = impl->graphicsQueueFamily_,
        .callbacks = VulkanCopyServiceCallbacks{
            .isDeviceLost = [implRaw]() -> bool {
                return implRaw->deviceLostObservers_.HasDeviceLost();
            },
            .deviceLostMessage = [implRaw](const char* operation) -> std::string {
                return implRaw->DeviceLostMessage(operation);
            },
            .recordVkFailure =
                [implRaw](const char* operation, VkResult result) {
                    implRaw->RecordVkFailure(operation, result);
                },
            .isFrameInProgress = [implRaw]() -> bool {
                return implRaw->frameExecutor_.IsFrameInProgress();
            },
            .markDeviceIdleAfterExternalWait =
                [implRaw]() { implRaw->frameExecutor_.MarkDeviceIdleAfterExternalWait(); },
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
            .getTextureLayout = [implRaw](TextureHandle handle) -> Result<VkImageLayout> {
                return implRaw->resourceManager_.GetTextureLayout(handle);
            },
            .setTextureLayout =
                [implRaw](TextureHandle handle, VkImageLayout layout) {
                    implRaw->resourceManager_.SetTextureLayout(handle, layout);
                },
        },
    });
    if (copyServiceInit.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(copyServiceInit).TakeError());
    }

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Logical device created");

    // ── Build the device ────────────────────────────────────────
    auto device = std::make_unique<VulkanDevice>();
    auto frameExecutorInit = impl->frameExecutor_.Init(VulkanFrameExecutorInitInfo{
        .device = impl->device_,
        .graphicsQueue = impl->graphicsQueue_,
        .graphicsQueueFamily = impl->graphicsQueueFamily_,
        .maxFramesInFlight = requestedFramesInFlight,
        .ownerDevice = *device,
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
        return Result<RHIDeviceCreateResult>::Err(std::move(frameExecutorInit).TakeError());
    }

    auto retirementTracker =
        ::duct::rhi::detail::BackendPresentationResourceRetirementTracker::Create(
            kMaxOutstandingPresentationRetirements);
    if (retirementTracker.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(retirementTracker).TakeError());
    }
    try {
        impl->presentationRetirementRecords_.reserve(kMaxOutstandingPresentationRetirements);
        impl->retiredGenerationRecords_.reserve(kMaxOutstandingPresentationRetirements);
    } catch (const std::bad_alloc&) {
        return Result<RHIDeviceCreateResult>::Err(
            ErrorCode::PoolExhausted, "Vulkan retirement payload storage allocation failed",
            ErrorSubsystem::Rendering);
    }
    impl->presentationRetirementTracker_.emplace(std::move(retirementTracker).Unwrap());

    const VkSurfaceKHR primarySurface = impl->bootstrapSurface_;
    impl->bootstrapSurface_ = VK_NULL_HANDLE;
    auto primaryTarget = impl->CreatePresentationTargetRecord(
        window,
        PresentationTargetDesc{
            .preferredPresentMode = config.preferredPresentMode,
            .pacingRole = PresentationPacingRole::PrimaryFramePacer,
            .transferSource = config.requireSwapchainTransferSrc,
            .debugName = "PrimaryPresentationTarget",
        },
        true, primarySurface);
    if (primaryTarget.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(primaryTarget).TakeError());
    }
    const PresentationTargetHandle primaryHandle = primaryTarget.Unwrap();
    device->impl_ = std::move(impl);

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "VulkanDevice initialized successfully");
    std::unique_ptr<RHIDevice> rhiDevice = std::move(device);
    return Result<RHIDeviceCreateResult>::Ok(
        RHIDeviceCreateResult(std::move(rhiDevice), primaryHandle));
}

void VulkanDevice::WaitIdle() noexcept {
    if (impl_ && impl_->device_ != VK_NULL_HANDLE) {
        impl_->frameExecutor_.WaitIdle();
    }
}

auto VulkanDevice::WaitForFrameCompletion(FrameResourceContext context) -> Result<void> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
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
        return Result<GpuRetirementToken>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                               duct::ErrorSubsystem::Rendering);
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

// ── GetFrameResourceContext ──────────────────────────────────────

auto VulkanDevice::GetFrameResourceContext() const -> Result<FrameResourceContext> {
    if (!impl_) {
        return Result<FrameResourceContext>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->frameExecutor_.GetFrameResourceContext();
}

// ── BeginCommandList ──────────────────────────────────────────────

auto VulkanDevice::BeginCommandList() -> Result<RHICommandList*> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<RHICommandList*>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                            duct::ErrorSubsystem::Rendering);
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

auto VulkanDevice::CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle> {
    if (!impl_) {
        return Result<BufferHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                         duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.CreateBuffer(desc);
}

auto VulkanDevice::GetPlacedBufferRequirements(const BufferDesc& desc, GpuMemoryDomain domain) const
    -> Result<RhiPlacedResourceRequirements> {
    if (!impl_) {
        return Result<RhiPlacedResourceRequirements>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.GetPlacedBufferRequirements(desc, domain);
}

auto VulkanDevice::GetPlacedTextureRequirements(const TextureDesc& desc,
                                                GpuMemoryDomain domain) const
    -> Result<RhiPlacedResourceRequirements> {
    if (!impl_) {
        return Result<RhiPlacedResourceRequirements>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.GetPlacedTextureRequirements(desc, domain);
}

auto VulkanDevice::MergePlacedRequirements(
    std::span<const RhiPlacedResourceRequirements> requirements) const
    -> Result<RhiMergedBackingRequirement> {
    if (!impl_) {
        return Result<RhiMergedBackingRequirement>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.MergePlacedRequirements(requirements);
}

auto VulkanDevice::AllocateBackingBlock(const RhiBackingBlockDesc& desc)
    -> Result<RhiBackingBlockHandle> {
    if (!impl_) {
        return Result<RhiBackingBlockHandle>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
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
        return Result<BufferHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                         duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.CreatePlacedBuffer(desc);
}

auto VulkanDevice::CreatePlacedTexture(const RhiPlacedTextureDesc& desc) -> Result<TextureHandle> {
    if (!impl_) {
        return Result<TextureHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                          duct::ErrorSubsystem::Rendering);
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
        return Result<std::reference_wrapper<VulkanBuffer>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.GetBuffer(handle);
}

// ── Shader module ────────────────────────────────────────────────

auto VulkanDevice::CreateShaderModule(const ShaderModuleDesc& desc) -> Result<ShaderHandle> {
    if (!impl_) {
        return Result<ShaderHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                         duct::ErrorSubsystem::Rendering);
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
        return Result<std::reference_wrapper<VulkanShaderModule>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->pipelineManager_.GetShaderModule(handle);
}

// ── Pipeline layout ──────────────────────────────────────────────

auto VulkanDevice::CreatePipelineLayout(const PipelineLayoutDesc& desc) -> Result<PipelineHandle> {
    if (!impl_) {
        return Result<PipelineHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                           duct::ErrorSubsystem::Rendering);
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
        return Result<std::reference_wrapper<VulkanPipelineLayout>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->pipelineManager_.GetPipelineLayout(handle);
}

// ── Graphics pipeline ─────────────────────────────────────────────

auto VulkanDevice::CreateGraphicsPipeline(const GraphicsPipelineDesc& desc)
    -> Result<PipelineHandle> {
    if (!impl_) {
        return Result<PipelineHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                           duct::ErrorSubsystem::Rendering);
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
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->pipelineManager_.GetGraphicsPipeline(handle);
}

// ── Buffer info / write / copy ──────────────────────────────────

auto VulkanDevice::GetBufferInfo(BufferHandle handle) const -> Result<BufferInfo> {
    if (!impl_) {
        return Result<BufferInfo>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                       duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.GetBufferInfo(handle);
}

auto VulkanDevice::WriteBuffer(BufferHandle handle, std::uint64_t offset,
                               std::span<const std::byte> data) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.WriteBuffer(handle, offset, data);
}

auto VulkanDevice::CopyBuffer(BufferHandle src, BufferHandle dst, std::uint64_t srcOffset,
                              std::uint64_t dstOffset, std::uint64_t size) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    return impl_->copyService_.CopyBuffer(src, dst, srcOffset, dstOffset, size);
}

// ── CopyBufferToTexture ────────────────────────────────────────

auto VulkanDevice::CopyBufferToTexture(BufferHandle src, TextureHandle dst,
                                       const BufferTextureCopyRegion& region) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    return impl_->copyService_.CopyBufferToTexture(src, dst, region);
}

// ── ReadBuffer / CopyTextureToBuffer ───────────────────────────────

auto VulkanDevice::ReadBuffer(BufferHandle handle, std::uint64_t offset, std::span<std::byte> dst)
    -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    return impl_->copyService_.ReadBuffer(handle, offset, dst);
}

auto VulkanDevice::CopyTextureToBuffer(TextureHandle src, BufferHandle dst,
                                       const BufferTextureCopyRegion& region) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    return impl_->copyService_.CopyTextureToBuffer(src, dst, region);
}
// ── Texture ──────────────────────────────────────────────────────

auto VulkanDevice::CreateTexture(const TextureDesc& desc) -> Result<TextureHandle> {
    if (!impl_) {
        return Result<TextureHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                          duct::ErrorSubsystem::Rendering);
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
        return Result<TextureInfo>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                        duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.GetTextureInfo(handle);
}

auto VulkanDevice::CreateAccelerationStructure(const AccelerationStructureDesc& desc)
    -> Result<AccelerationStructureHandle> {
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<AccelerationStructureHandle>::Err(std::move(validation).TakeError());
    }
    return Result<AccelerationStructureHandle>::Err(
        ErrorCode::InvalidData,
        "Vulkan CreateAccelerationStructure is unsupported; acceleration "
        "structure resource ownership is not wired",
        duct::ErrorSubsystem::Rendering);
}

void VulkanDevice::DestroyAccelerationStructure(AccelerationStructureHandle /*handle*/) noexcept {}

auto VulkanDevice::GetAccelerationStructureInfo(AccelerationStructureHandle /*handle*/) const
    -> Result<AccelerationStructureInfo> {
    return Result<AccelerationStructureInfo>::Err(
        ErrorCode::InvalidData,
        "Vulkan GetAccelerationStructureInfo is unsupported; acceleration "
        "structure resource ownership is not wired",
        duct::ErrorSubsystem::Rendering);
}

auto VulkanDevice::GetTexture(TextureHandle handle)
    -> Result<std::reference_wrapper<VulkanTexture>> {
    if (!impl_) {
        return Result<std::reference_wrapper<VulkanTexture>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.GetTexture(handle);
}

auto VulkanDevice::GetTextureLayout(TextureHandle handle) const -> Result<VkImageLayout> {
    if (!impl_) {
        return Result<VkImageLayout>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                          duct::ErrorSubsystem::Rendering);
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
        return Result<SamplerHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                          duct::ErrorSubsystem::Rendering);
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
        return Result<std::reference_wrapper<VulkanSampler>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.GetSampler(handle);
}

// ── Bind group layout ────────────────────────────────────────────

auto VulkanDevice::CreateBindGroupLayout(const BindGroupLayoutDesc& desc)
    -> Result<BindGroupLayoutHandle> {
    if (!impl_) {
        return Result<BindGroupLayoutHandle>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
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
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->descriptorBinder_.GetDescriptorLayout(handle);
}

// ── Bind group allocation ─────────────────────────────────────

auto VulkanDevice::AllocateBindGroup(BindGroupLayoutHandle layout) -> Result<BindGroupHandle> {
    if (!impl_) {
        return Result<BindGroupHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                            duct::ErrorSubsystem::Rendering);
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
        return Result<VkDescriptorSet>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                            duct::ErrorSubsystem::Rendering);
    }
    return impl_->descriptorBinder_.GetDescriptorSet(handle);
}

auto VulkanDevice::ValidateBindGroupBinding(std::uint32_t groupIndex, PipelineHandle pipelineLayout,
                                            BindGroupHandle bindGroup) -> Result<VkDescriptorSet> {
    if (!impl_) {
        return Result<VkDescriptorSet>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                            duct::ErrorSubsystem::Rendering);
    }
    auto slotsResult = impl_->pipelineManager_.GetPipelineLayoutBindGroupLayouts(pipelineLayout);
    if (slotsResult.IsErr()) {
        return Result<VkDescriptorSet>::Err(std::move(slotsResult).TakeError());
    }
    return impl_->descriptorBinder_.ValidateBindGroupBinding(groupIndex, slotsResult.Unwrap().get(),
                                                             bindGroup);
}

// ── UpdateBindGroup ───────────────────────────────────────────

auto VulkanDevice::UpdateBindGroup(std::span<const BindGroupWrite> writes) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    return impl_->descriptorBinder_.UpdateBindGroup(writes);
}

} // namespace duct::rhi::vulkan
