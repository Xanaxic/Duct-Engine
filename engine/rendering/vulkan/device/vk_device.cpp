#include "engine/rendering/vulkan/vk_device_internal.h"

#include "engine/rendering/vulkan/execution/vk_frame_executor.h"
#include "engine/rendering/vulkan/pipeline/vk_pipeline_manager.h"
#include "engine/rendering/vulkan/presentation/vk_swapchain.h"
#include "engine/rendering/vulkan/resources/vk_resource_manager.h"
#include "engine/rendering/vulkan/resources/vk_sampler.h"
#include "engine/rendering/vulkan/vk_buffer.h"
#include "engine/rendering/vulkan/vk_command_list.h"
#include "engine/rendering/vulkan/vk_common.h"
#include "engine/rendering/vulkan/vk_copy_service.h"
#include "engine/rendering/vulkan/vk_descriptor_binder.h"
#include "engine/rendering/vulkan/vk_frame.h"
#include "engine/rendering/vulkan/vk_physical_device.h"
#include "engine/rendering/vulkan/vk_swapchain_status.h"
#include "engine/rendering/vulkan/vk_texture.h"
#include "vk_instance.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/platform/vulkan_surface.h"
#include <vulkan/vulkan.h>

#include <algorithm>
#include <cassert>
#include <cstring>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace duct::rhi::vulkan {

using namespace device_detail;

namespace {

auto ValidateImageFormat(VkPhysicalDevice physical, const TextureDesc& desc,
                         TextureFormatSupport support, std::uint32_t volumeLimit) -> Result<void> {
    DUCT_TRY_ASSIGN(auto image, MakeImageCreateInfo(desc));
    if (desc.dimension == TextureDimension::Texture3D)
        DUCT_TRY(ValidateTexture3DExtent(desc, volumeLimit));
    DUCT_TRY(ValidateTextureFormatSupport(desc, support));
    VkImageFormatProperties limits{};
    const auto result = vkGetPhysicalDeviceImageFormatProperties(
        physical, image.format, image.imageType, image.tiling, image.usage, image.flags, &limits);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(MakeVkError("vkGetPhysicalDeviceImageFormatProperties", result,
                                             result == VK_ERROR_FORMAT_NOT_SUPPORTED
                                                 ? ErrorCode::InvalidData
                                                 : ErrorCode::BackendFailure)
                                     .WithContext(FormatName(desc.format)));
    }
    if (desc.width > limits.maxExtent.width || desc.height > limits.maxExtent.height ||
        desc.depth > limits.maxExtent.depth || desc.mipLevels > limits.maxMipLevels ||
        desc.arrayLayers > limits.maxArrayLayers) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string("Vulkan image ") + FormatName(desc.format) +
                                     " exceeds extent, layer or mip limits for its usage",
                                 ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

} // namespace

Device::Impl::~Impl() {
    Destroy();
}

void Device::Impl::Destroy() noexcept {
    if (device_ != VK_NULL_HANDLE && !deviceLostObservers_.HasDeviceLost()) {
        const VkResult waitResult = vkDeviceWaitIdle(device_);
        RecordVkFailure("vkDeviceWaitIdle", waitResult);
        if (waitResult == VK_SUCCESS && presentQueue_ != VK_NULL_HANDLE) {
            const VkResult presentWaitResult = vkQueueWaitIdle(presentQueue_);
            RecordVkFailure("vkQueueWaitIdle(presentation shutdown)", presentWaitResult);
        }
    }

    frameExecutor_.Shutdown();

    for (auto& record : timestampPools_) {
        if (record.pool != VK_NULL_HANDLE) {
            vkDestroyQueryPool(device_, record.pool, nullptr);
        }
    }
    timestampPools_.clear();

    copyService_.Shutdown();
    pipelineManager_.Shutdown();
    descriptorBinder_.Shutdown();
    for (auto& structure : accelerationStructures_)
        if (structure.native != VK_NULL_HANDLE)
            destroyAs_(device_, structure.native, nullptr);
    accelerationStructures_.clear();
    resourceManager_.Shutdown();

    presentationOwner_.reset();

    if (device_ != VK_NULL_HANDLE) {
        vkDestroyDevice(device_, nullptr);
        device_ = VK_NULL_HANDLE;
    }

    if (bootstrapSurface_ != VK_NULL_HANDLE && instance_.Get() != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(instance_.Get(), bootstrapSurface_, nullptr);
        bootstrapSurface_ = VK_NULL_HANDLE;
    }
}

void Device::Impl::RecordTrackingFailure(std::string message) {
    if (deviceLostObservers_.HasDeviceLost()) {
        return;
    }
    DUCT_LOG_ERROR(log::Category{"Vulkan"}, "%s", message.c_str());
    deviceLostObservers_.NotifyAfterGpuDrain(
        DeviceLostInfo{
            .error = ErrorCode::DeviceLost,
            .message = std::move(message),
        },
        [this]() -> Result<void> {
            const VkResult result = vkDeviceWaitIdle(device_);
            RecordVkFailure("vkDeviceWaitIdle(untrackable work)", result);
            if (result != VK_SUCCESS) {
                return Result<void>::Err(MakeVkError("vkDeviceWaitIdle(untrackable work)", result));
            }
            resourceManager_.MarkTerminalGpuDrain();
            return Result<void>::Ok();
        });
}

void Device::Impl::RecordVkFailure(const char* operation, VkResult result) {
    if (result == VK_ERROR_DEVICE_LOST && !deviceLostObservers_.HasDeviceLost()) {
        const std::string message = BuildVkErrorMessage(operation, result);
        DUCT_LOG_ERROR(log::Category{"Vulkan"}, "%s", message.c_str());
        deviceLostObservers_.NotifyOnce(DeviceLostInfo{.message = message});
    }
}

auto Device::Impl::DeviceLostMessage(const char* operation) const -> std::string {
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

// ── Device ────────────────────────────────────────────────

Device::Device() noexcept = default;

Device::Device(Device&& other) noexcept
    : rhi::Device(std::move(other)), impl_(std::move(other.impl_)) {}

auto Device::operator=(Device&& other) noexcept -> Device& {
    if (this != &other) {
        rhi::Device::operator=(std::move(other));
        impl_ = std::move(other.impl_);
    }
    return *this;
}

Device::~Device() = default;

// ── Device overrides ─────────────────────────────────────────

Backend Device::GetBackend() const noexcept {
    return Backend::Vulkan;
}

auto Device::GetFeatureProfile() const noexcept -> const FeatureProfile& {
    assert(impl_ && "Device::GetFeatureProfile called before initialization");
    return impl_->featureProfile_;
}

auto Device::GetValidationDiagnostics() const noexcept -> ValidationDiagnosticsHandle {
    return impl_ ? impl_->instance_.GetValidationDiagnostics() : ValidationDiagnosticsHandle{};
}

bool Device::IsDeviceLost() const noexcept {
    return impl_ && impl_->deviceLostObservers_.HasDeviceLost();
}

auto Device::RegisterDeviceLostObserver(DeviceLostObserverCallback callback)
    -> Result<DeviceLostObserverId> {
    if (!impl_) {
        return Result<DeviceLostObserverId>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->deviceLostObservers_.Register(std::move(callback));
}

void Device::UnregisterDeviceLostObserver(DeviceLostObserverId id) noexcept {
    if (!impl_) {
        return;
    }
    impl_->deviceLostObservers_.Unregister(id);
}

auto Device::GetPreferredDepthFormat() const noexcept -> Format {
    return impl_ ? impl_->preferredDepthFormat_ : Format::Undefined;
}

auto Device::QueryTextureFormatSupport(Format format) const noexcept -> TextureFormatSupport {
    if (!impl_ || ToVkFormat(format) == VK_FORMAT_UNDEFINED ||
        (FormatBlockLayout(format).compressed &&
         !impl_->featureProfile_.supportsTextureCompression))
        return {};
    VkFormatProperties properties{};
    vkGetPhysicalDeviceFormatProperties(impl_->physicalDevice_, ToVkFormat(format), &properties);
    const auto flags = properties.optimalTilingFeatures;
    VkImageFormatProperties cube{};
    const auto result = vkGetPhysicalDeviceImageFormatProperties(
        impl_->physicalDevice_, ToVkFormat(format), VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
        VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT, &cube);
    const bool storage = (flags & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) != 0;
    return {(flags & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0,
            (flags & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0,
            result == VK_SUCCESS && cube.maxArrayLayers >= 6, storage, storage};
}

auto Device::IsDepthFormatSupported(Format format) const noexcept -> bool {
    if (!impl_ || impl_->physicalDevice_ == VK_NULL_HANDLE || !IsDepthFormat(format)) {
        return false;
    }
    return detail::ProbeDepthAttachmentSupport(impl_->physicalDevice_, format);
}

// ── Device::Create ────────────────────────────────────────

auto Device::Create(const Config& config, const AdapterInfo& adapter,
                    const platform::Window& window) -> Result<DeviceCreateResult> {

    auto impl = std::make_unique<Impl>();
    std::uint32_t requestedFramesInFlight = config.maxFramesInFlight;
    if (requestedFramesInFlight == 0) {
        requestedFramesInFlight = 1;
    }

    // ── Get surface extensions from platform ────────────────────
    auto surfaceExtensions = platform::GetRequiredVulkanInstanceExtensions(window);
    bool surfaceMaintenanceEnabled = false;
#if defined(VK_EXT_surface_maintenance1)
    auto surfaceMaintenanceSupport =
        InstanceExtensionSupported(VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
    auto surfaceCapabilities2Support =
        InstanceExtensionSupported(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
    if (surfaceMaintenanceSupport.IsErr()) {
        return Result<DeviceCreateResult>::Err(std::move(surfaceMaintenanceSupport).TakeError());
    }
    if (surfaceCapabilities2Support.IsErr()) {
        return Result<DeviceCreateResult>::Err(std::move(surfaceCapabilities2Support).TakeError());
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
    auto instanceResult = Instance::Create("Duct Engine", config.validationPolicy,
                                           config.enableDebugLabels, surfaceExtensions);

    if (instanceResult.IsErr()) {
        return Result<DeviceCreateResult>::Err(std::move(instanceResult).TakeError());
    }
    impl->instance_ = std::move(instanceResult).Unwrap();

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Vulkan instance created");

    // ── Create surface ──────────────────────────────────────────
    auto surfaceResult = platform::CreateVulkanSurface(impl->instance_.Get(), window);
    if (surfaceResult.IsErr()) {
        return Result<DeviceCreateResult>::Err(std::move(surfaceResult).TakeError());
    }
    impl->bootstrapSurface_ = surfaceResult.Unwrap();
    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Vulkan surface created");

    // ── Select physical device ──────────────────────────────────
    auto physicalDeviceResult =
        SelectPhysicalDevice(impl->instance_.Get(), impl->bootstrapSurface_, adapter);
    if (physicalDeviceResult.IsErr()) {
        return Result<DeviceCreateResult>::Err(std::move(physicalDeviceResult).TakeError());
    }
    const auto& physicalInfo = physicalDeviceResult.Unwrap();
    impl->physicalDevice_ = physicalInfo.device;
    impl->graphicsQueueFamily_ = physicalInfo.graphicsQueueFamily;
    impl->presentQueueFamily_ = physicalInfo.presentQueueFamily;
    impl->preferredDepthFormat_ = physicalInfo.preferredDepthFormat;
    std::uint32_t queueFamilyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physicalInfo.device, &queueFamilyCount, nullptr);
    std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(physicalInfo.device, &queueFamilyCount,
                                             queueFamilies.data());
    const auto timestampBits = queueFamilies[physicalInfo.graphicsQueueFamily].timestampValidBits;
    QueueTopology topology{.exclusiveQueueOwnership = true};
    std::array<std::uint32_t, kGpuQueueCount> workFamilies{physicalInfo.graphicsQueueFamily,
                                                           physicalInfo.graphicsQueueFamily,
                                                           physicalInfo.graphicsQueueFamily};
    if (!config.forceSingleQueue) {
        if (physicalInfo.computeQueueFamily) {
            topology.actual[QueueIndex(GpuQueueClass::Compute)] = GpuQueueClass::Compute;
            workFamilies[QueueIndex(GpuQueueClass::Compute)] = *physicalInfo.computeQueueFamily;
        }
        if (physicalInfo.copyQueueFamily) {
            topology.actual[QueueIndex(GpuQueueClass::Copy)] = GpuQueueClass::Copy;
            workFamilies[QueueIndex(GpuQueueClass::Copy)] = *physicalInfo.copyQueueFamily;
        }
    }
    for (std::size_t channel = 0; channel < kGpuQueueCount; ++channel) {
        if (QueueIndex(topology.actual[channel]) != channel)
            continue;
        const auto& family = queueFamilies[workFamilies[channel]];
        const auto extent = family.minImageTransferGranularity;
        topology.channels[channel] = {
            .graphics = (family.queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0,
            .compute = (family.queueFlags & VK_QUEUE_COMPUTE_BIT) != 0,
            .copy = true,
            .imageTransferGranularity = {extent.width, extent.height, extent.depth},
            .timestampValidBits = family.timestampValidBits,
        };
    }
    for (std::size_t logical = 0; logical < kGpuQueueCount; ++logical) {
        const auto actual = QueueIndex(topology.actual[logical]);
        const auto& caps = topology.channels[actual];
        DUCT_LOG_INFO(log::Category{"Vulkan"},
                      "Work queue %zu -> %zu: family %u, index 0, image granularity %ux%ux%u, "
                      "timestamp bits %u",
                      logical, actual, workFamilies[actual], caps.imageTransferGranularity[0],
                      caps.imageTransferGranularity[1], caps.imageTransferGranularity[2],
                      caps.timestampValidBits);
    }
    auto memoryBudgetSupport = detail::DeviceExtensionSupported(
        impl->physicalDevice_, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    if (memoryBudgetSupport.IsErr()) {
        return Result<DeviceCreateResult>::Err(
            std::move(memoryBudgetSupport)
                .TakeError()
                .WithContext("probing VK_EXT_memory_budget support"));
    }
    const bool supportsMemoryBudget = memoryBudgetSupport.Unwrap();
    bool supportsPresentFences = false;
#if defined(VK_EXT_swapchain_maintenance1)
    auto presentMaintenanceSupport = detail::DeviceExtensionSupported(
        impl->physicalDevice_, VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);
    if (presentMaintenanceSupport.IsErr()) {
        return Result<DeviceCreateResult>::Err(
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
    const bool supportsBufferDeviceAddress = physicalInfo.features12.bufferDeviceAddress == VK_TRUE;
    const std::array rayQueryExtensions{VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
                                        VK_KHR_RAY_QUERY_EXTENSION_NAME,
                                        VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME};
    bool rayQueryExtensionsAvailable = true;
    for (const auto* extension : rayQueryExtensions) {
        if (!supportsBufferDeviceAddress || !rayQueryExtensionsAvailable)
            break;
        DUCT_TRY_ASSIGN(rayQueryExtensionsAvailable,
                        detail::DeviceExtensionSupported(impl->physicalDevice_, extension));
    }
    VkPhysicalDeviceAccelerationStructureFeaturesKHR acceleration{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR};
    VkPhysicalDeviceRayQueryFeaturesKHR rayQuery{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
    if (supportsBufferDeviceAddress && rayQueryExtensionsAvailable) {
        acceleration.pNext = &rayQuery;
        VkPhysicalDeviceFeatures2 candidate{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        candidate.pNext = &acceleration;
        vkGetPhysicalDeviceFeatures2(impl->physicalDevice_, &candidate);
    }
    const bool inlineRayQuery =
        detail::SupportsInlineRayQuery(supportsBufferDeviceAddress, rayQueryExtensionsAvailable,
                                       acceleration.accelerationStructure, rayQuery.rayQuery);
    const BindlessFeatureSupport bindlessSupport = BuildBindlessFeatureSupport(physicalInfo);
    const bool supportsBindlessBaseline = SupportsBindlessBaseline(bindlessSupport);
    impl->featureProfile_ = FeatureProfile{
        .backend = Backend::Vulkan,
        .maxPushConstantBytes = physicalInfo.properties.limits.maxPushConstantsSize,
        .maxBindGroups = physicalInfo.properties.limits.maxBoundDescriptorSets,
        .supportsSeparateTextureSampler = false,
        .supportsCombinedImageSampler = true,
        .supportsDedicatedCopyQueue = topology.Resolve(GpuQueueClass::Copy) == GpuQueueClass::Copy,
        .supportsBindless = supportsBindlessBaseline,
        .supportsDeviceLocalHostVisibleMemory = false,
        .supportsBufferDeviceAddress = supportsBufferDeviceAddress,
        .supportsMemoryBudget = supportsMemoryBudget,
        .limits =
            DeviceLimits{
                .maxTexture2DDimension = physicalInfo.properties.limits.maxImageDimension2D,
                .maxTexture2DArrayLayers = physicalInfo.properties.limits.maxImageArrayLayers,
                .maxTexture3DDimension = physicalInfo.properties.limits.maxImageDimension3D,
                .maxStorageBufferRange = physicalInfo.properties.limits.maxStorageBufferRange,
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
                .timestampPeriodNs = physicalInfo.properties.limits.timestampPeriod,
                .maxSamplerAnisotropy = physicalInfo.features.samplerAnisotropy
                                            ? physicalInfo.properties.limits.maxSamplerAnisotropy
                                            : 1.0F,
                .maxSamplerLodBias = physicalInfo.properties.limits.maxSamplerLodBias,
                .maxFragmentSamplers =
                    std::min(physicalInfo.properties.limits.maxPerStageDescriptorSamplers,
                             physicalInfo.properties.limits.maxDescriptorSetSamplers),
                .maxFragmentSampledImages =
                    std::min(physicalInfo.properties.limits.maxPerStageDescriptorSampledImages,
                             physicalInfo.properties.limits.maxDescriptorSetSampledImages),
                .timestampValidBits = timestampBits,
                .timestampQueries = timestampBits != 0,
            },
    };
    impl->featureProfile_.indexedTableFailure =
        device_detail::EvaluateIndexedTable(impl->featureProfile_, physicalInfo, config);

    DUCT_LOG_INFO(log::Category{"Vulkan"},
                  "Physical device: '%s', graphicsQueue=%u, presentQueue=%u, dynamicRendering=%d",
                  physicalInfo.properties.deviceName, impl->graphicsQueueFamily_,
                  impl->presentQueueFamily_, physicalInfo.supportsDynamicRendering ? 1 : 0);

    // ── Create logical device ───────────────────────────────────
    // Use separate queue families if they differ.
    std::vector<VkDeviceQueueCreateInfo> queueCreateInfos;
    std::set<std::uint32_t> uniqueQueueFamilies = {impl->graphicsQueueFamily_,
                                                   impl->presentQueueFamily_};
    uniqueQueueFamilies.insert(workFamilies.begin(), workFamilies.end());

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

    // Depth/normal passes reuse the shading vertex shader and discard its lightmap outputs.
    VkPhysicalDeviceMaintenance4Features maintenance4Feature{};
    maintenance4Feature.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES;
    maintenance4Feature.maintenance4 = physicalInfo.features13.maintenance4;
    dynamicRenderingFeature.pNext = &maintenance4Feature;

    // Enable synchronization2 (Vulkan 1.3 core, needed for dynamic rendering).
    VkPhysicalDeviceSynchronization2Features synchronization2Feature{};
    synchronization2Feature.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES;
    synchronization2Feature.synchronization2 = VK_TRUE;
    synchronization2Feature.pNext = &dynamicRenderingFeature;

    VkPhysicalDeviceVulkan12Features vulkan12Feature{};
    vulkan12Feature.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    vulkan12Feature.timelineSemaphore = VK_TRUE;
    vulkan12Feature.hostQueryReset = physicalInfo.features12.hostQueryReset;
    impl->copyTimestampReset_ =
        vulkan12Feature.hostQueryReset && !config.disableCopyQueueTimestamps;
    vulkan12Feature.bufferDeviceAddress = supportsBufferDeviceAddress ? VK_TRUE : VK_FALSE;
    if (impl->featureProfile_.supportsIndexedMaterialTable) {
        vulkan12Feature.descriptorBindingPartiallyBound = VK_TRUE;
        vulkan12Feature.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
        vulkan12Feature.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    }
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
    if (inlineRayQuery) {
        acceleration = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR};
        acceleration.accelerationStructure = VK_TRUE;
        acceleration.pNext = &rayQuery;
        rayQuery.pNext = &synchronization2Feature;
        rayQuery.rayQuery = VK_TRUE;
        vulkan12Feature.pNext = &acceleration;
    }

    VkPhysicalDeviceFeatures deviceFeatures{};
    deviceFeatures.samplerAnisotropy = physicalInfo.features.samplerAnisotropy;
    deviceFeatures.fillModeNonSolid = physicalInfo.features.fillModeNonSolid;
    deviceFeatures.textureCompressionBC = physicalInfo.features.textureCompressionBC;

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

    // Optional clock correlation serves product timing independently of Tracy.
    DUCT_TRY_ASSIGN(impl->timestampClockCalibration_,
                    detail::DeviceExtensionSupported(physicalInfo.device,
                                                     VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME));
    std::vector<const char*> deviceExtensions = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
    };
    if (supportsMemoryBudget) {
        deviceExtensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    }
    if (impl->timestampClockCalibration_) {
        deviceExtensions.push_back(VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME);
    }
#if defined(VK_EXT_swapchain_maintenance1)
    if (supportsPresentFences) {
        deviceExtensions.push_back(VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);
    }
#endif

    if (inlineRayQuery)
        deviceExtensions.insert(deviceExtensions.end(), rayQueryExtensions.begin(),
                                rayQueryExtensions.end());

    deviceCreateInfo.enabledExtensionCount = static_cast<std::uint32_t>(deviceExtensions.size());
    deviceCreateInfo.ppEnabledExtensionNames = deviceExtensions.data();

    VkDevice logicalDevice = VK_NULL_HANDLE;
    const VkResult deviceResult =
        vkCreateDevice(impl->physicalDevice_, &deviceCreateInfo, nullptr, &logicalDevice);
    if (deviceResult != VK_SUCCESS) {
        return Result<DeviceCreateResult>::Err(ErrorCode::PipelineCreationFailed,
                                               BuildVkErrorMessage("vkCreateDevice", deviceResult),
                                               duct::ErrorSubsystem::Rendering);
    }
    impl->device_ = logicalDevice;
    if (inlineRayQuery) {
        const auto proc = [&](const char* name) {
            return vkGetDeviceProcAddr(logicalDevice, name);
        };
        impl->createAs_ = reinterpret_cast<PFN_vkCreateAccelerationStructureKHR>(
            proc("vkCreateAccelerationStructureKHR"));
        impl->destroyAs_ = reinterpret_cast<PFN_vkDestroyAccelerationStructureKHR>(
            proc("vkDestroyAccelerationStructureKHR"));
        impl->getAsSizes_ = reinterpret_cast<PFN_vkGetAccelerationStructureBuildSizesKHR>(
            proc("vkGetAccelerationStructureBuildSizesKHR"));
        impl->commandBuildAs_ = reinterpret_cast<PFN_vkCmdBuildAccelerationStructuresKHR>(
            proc("vkCmdBuildAccelerationStructuresKHR"));
        impl->getAsAddress_ = reinterpret_cast<PFN_vkGetAccelerationStructureDeviceAddressKHR>(
            proc("vkGetAccelerationStructureDeviceAddressKHR"));
        if (!impl->createAs_ || !impl->destroyAs_ || !impl->getAsSizes_ || !impl->commandBuildAs_ ||
            !impl->getAsAddress_) {
            return Result<DeviceCreateResult>::Err(
                ErrorCode::NotInitialized, "Vulkan inline ray query entry points are incomplete",
                ErrorSubsystem::Rendering);
        }
        VkPhysicalDeviceAccelerationStructurePropertiesKHR properties{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
        VkPhysicalDeviceProperties2 info{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        info.pNext = &properties;
        vkGetPhysicalDeviceProperties2(impl->physicalDevice_, &info);
        impl->featureProfile_.supportsAccelerationStructures = true;
        impl->featureProfile_.supportsInlineRayQuery = true;
        auto& limits = impl->featureProfile_.limits;
        limits.minAccelerationStructureScratchOffsetAlignment =
            properties.minAccelerationStructureScratchOffsetAlignment;
        limits.maxAccelerationStructureGeometryCount = properties.maxGeometryCount;
        limits.maxAccelerationStructurePrimitiveCount = properties.maxPrimitiveCount;
        limits.maxAccelerationStructureInstanceCount = properties.maxInstanceCount;
    }
    DUCT_TRY(impl->InitializeTimestampClock());
    impl->featureProfile_.supportsTextureCompression =
        deviceFeatures.textureCompressionBC == VK_TRUE;
    impl->featureProfile_.supportsWireframeFill = deviceFeatures.fillModeNonSolid == VK_TRUE;
    auto* implRaw = impl.get();
    auto resourceManagerInit = impl->resourceManager_.Init(ResourceManagerInitInfo{
        .device = impl->device_,
        .physicalDevice = impl->physicalDevice_,
        .backingBlockAlignment = impl->featureProfile_.limits.backingBlockAlignment,
        .allocatorInfo =
            GpuAllocatorInitInfo{
                .instance = impl->instance_.Get(),
                .physicalDevice = impl->physicalDevice_,
                .device = impl->device_,
                .vulkanApiVersion = VK_API_VERSION_1_3,
                .enableMemoryBudget = supportsMemoryBudget,
                .enableBufferDeviceAddress = supportsBufferDeviceAddress,
            },
        .stagingQueueFamilies = {workFamilies[0], workFamilies[2]},
        .callbacks = ResourceManagerCallbacks{
            .isDeviceLost = [implRaw]() -> bool {
                return implRaw->deviceLostObservers_.HasDeviceLost();
            },
            .deviceLostMessage = [implRaw](const char* operation) -> std::string {
                return implRaw->DeviceLostMessage(operation);
            },
            .hasUnsubmittedCommands =
                [implRaw]() { return implRaw->frameExecutor_.HasUnsubmittedCommands(); },
            .lastSubmittedFrontier =
                [implRaw]() { return implRaw->frameExecutor_.GetLastSubmittedFrontier(); },
            .completedFrontier =
                [implRaw]() { return implRaw->frameExecutor_.GetCompletedFrontier(); },
        },
    });
    if (resourceManagerInit.IsErr()) {
        return Result<DeviceCreateResult>::Err(std::move(resourceManagerInit).TakeError());
    }
    impl->featureProfile_.supportsDeviceLocalHostVisibleMemory =
        impl->resourceManager_.SupportsDeviceLocalHostVisible();

    std::function<Result<VkAccelerationStructureKHR>(AccelerationStructureHandle)> getTlas;
    if (inlineRayQuery) {
        getTlas =
            [implRaw](AccelerationStructureHandle handle) -> Result<VkAccelerationStructureKHR> {
            DUCT_TRY_ASSIGN(const auto record, implRaw->GetAccelerationStructure(handle));
            if (record.get().info.kind != AccelerationStructureKind::TopLevel) {
                return Result<VkAccelerationStructureKHR>::Err(
                    ErrorCode::InvalidData, "Vulkan shader AS binding requires a TLAS",
                    ErrorSubsystem::Rendering);
            }
            return Result<VkAccelerationStructureKHR>::Ok(record.get().native);
        };
    }
    auto descriptorBinderInit = impl->descriptorBinder_.Init(DescriptorBinderInitInfo{
        .device = impl->device_,
        .uniformBufferOffsetAlignment =
            physicalInfo.properties.limits.minUniformBufferOffsetAlignment,
        .maxUniformBufferRange = physicalInfo.properties.limits.maxUniformBufferRange,
        .storageBufferOffsetAlignment =
            physicalInfo.properties.limits.minStorageBufferOffsetAlignment,
        .maxStorageBufferRange = physicalInfo.properties.limits.maxStorageBufferRange,
        .callbacks = DescriptorBinderCallbacks{
            .isDeviceLost = [implRaw]() -> bool {
                return implRaw->deviceLostObservers_.HasDeviceLost();
            },
            .deviceLostMessage = [implRaw](const char* operation) -> std::string {
                return implRaw->DeviceLostMessage(operation);
            },
            .getBuffer = [implRaw](BufferHandle handle) -> Result<std::reference_wrapper<Buffer>> {
                return implRaw->resourceManager_.GetBuffer(handle);
            },
            .getBufferInfo = [implRaw](BufferHandle handle) -> Result<BufferInfo> {
                return implRaw->resourceManager_.GetBufferInfo(handle);
            },
            .getTexture =
                [implRaw](TextureHandle handle) -> Result<std::reference_wrapper<Texture>> {
                return implRaw->resourceManager_.GetTexture(handle);
            },
            .getTextureInfo = [implRaw](TextureHandle handle) -> Result<TextureInfo> {
                return implRaw->resourceManager_.GetTextureInfo(handle);
            },
            .getSampler =
                [implRaw](SamplerHandle handle) -> Result<std::reference_wrapper<Sampler>> {
                return implRaw->resourceManager_.GetSampler(handle);
            },
            .getTlas = std::move(getTlas),
        },
        .indexedVersions = impl->featureProfile_.limits.indexedTableVersions,
        .indexedTable = config.indexedTable.value_or(IndexedTableReservation{}),
    });
    if (descriptorBinderInit.IsErr()) {
        return Result<DeviceCreateResult>::Err(std::move(descriptorBinderInit).TakeError());
    }

    auto pipelineManagerInit = impl->pipelineManager_.Init(PipelineManagerInitInfo{
        .device = impl->device_,
        .featureProfile = &impl->featureProfile_,
        .maxBindGroups = impl->featureProfile_.maxBindGroups,
        .maxPushConstantBytes = impl->featureProfile_.maxPushConstantBytes,
        .callbacks = PipelineManagerCallbacks{
            .isDeviceLost = [implRaw]() -> bool {
                return implRaw->deviceLostObservers_.HasDeviceLost();
            },
            .deviceLostMessage = [implRaw](const char* operation) -> std::string {
                return implRaw->DeviceLostMessage(operation);
            },
            .getDescriptorLayout = [implRaw](BindGroupLayoutHandle handle)
                -> Result<std::reference_wrapper<DescriptorLayout>> {
                return implRaw->descriptorBinder_.GetDescriptorLayout(handle);
            },
            .recordFailure =
                [implRaw](const char* operation, VkResult result) {
                    implRaw->RecordVkFailure(operation, result);
                },
        },
    });
    if (pipelineManagerInit.IsErr()) {
        return Result<DeviceCreateResult>::Err(std::move(pipelineManagerInit).TakeError());
    }

    // ── Get queues ──────────────────────────────────────────────
    vkGetDeviceQueue(impl->device_, impl->graphicsQueueFamily_, 0, &impl->graphicsQueue_);
    vkGetDeviceQueue(impl->device_, impl->presentQueueFamily_, 0, &impl->presentQueue_);
    std::array<VkQueue, kGpuQueueCount> workQueues{impl->graphicsQueue_};
    for (std::size_t channel = 1; channel < workQueues.size(); ++channel) {
        if (QueueIndex(topology.actual[channel]) == channel)
            vkGetDeviceQueue(impl->device_, workFamilies[channel], 0, &workQueues[channel]);
    }

    auto copyServiceInit = impl->copyService_.Init(CopyServiceInitInfo{
        .device = impl->device_,
        .graphicsQueue = impl->graphicsQueue_,
        .graphicsQueueFamily = impl->graphicsQueueFamily_,
        .callbacks = CopyServiceCallbacks{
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
            .getBuffer = [implRaw](BufferHandle handle) -> Result<std::reference_wrapper<Buffer>> {
                return implRaw->resourceManager_.GetBuffer(handle);
            },
            .getBufferInfo = [implRaw](BufferHandle handle) -> Result<BufferInfo> {
                return implRaw->resourceManager_.GetBufferInfo(handle);
            },
            .getTexture =
                [implRaw](TextureHandle handle) -> Result<std::reference_wrapper<Texture>> {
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
        return Result<DeviceCreateResult>::Err(std::move(copyServiceInit).TakeError());
    }

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Logical device created");

    // ── Build the device ────────────────────────────────────────
    auto device = std::make_unique<Device>();
    auto frameExecutorInit = impl->frameExecutor_.Init(FrameExecutorInitInfo{
        .device = impl->device_,
        .graphicsQueue = impl->graphicsQueue_,
        .graphicsQueueFamily = impl->graphicsQueueFamily_,
        .queueFamilies = workFamilies,
        .queues = workQueues,
        .topology = topology,
        .maxFramesInFlight = requestedFramesInFlight,
        .ownerDevice = *device,
        .callbacks = FrameExecutorCallbacks{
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
            .collectRetired = [implRaw]() { implRaw->resourceManager_.CollectRetired(); },
            .commitTextureLayout =
                [implRaw](TextureHandle handle, VkImageLayout layout) {
                    implRaw->resourceManager_.SetTextureLayout(handle, layout);
                },
        },
    });
    if (frameExecutorInit.IsErr()) {
        return Result<DeviceCreateResult>::Err(std::move(frameExecutorInit).TakeError());
    }

    auto presentationOwner = PresentationOwner::Create(PresentationOwnerCreateInfo{
        .instance = impl->instance_.Get(),
        .physicalDevice = impl->physicalDevice_,
        .device = impl->device_,
        .presentQueue = impl->presentQueue_,
        .graphicsQueueFamily = impl->graphicsQueueFamily_,
        .presentQueueFamily = impl->presentQueueFamily_,
        .maxFramesInFlight = requestedFramesInFlight,
        .presentFenceEnabled = supportsPresentFences,
        .callbacks = PresentationOwnerCallbacks{
            .recordTrackingFailure =
                [implRaw](std::string message) {
                    implRaw->RecordTrackingFailure(std::move(message));
                },
            .recordVkFailure =
                [implRaw](const char* operation, VkResult result) {
                    implRaw->RecordVkFailure(operation, result);
                },
        },
    });
    if (presentationOwner.IsErr()) {
        return Result<DeviceCreateResult>::Err(std::move(presentationOwner).TakeError());
    }
    impl->presentationOwner_ = std::move(presentationOwner).Unwrap();

    const VkSurfaceKHR primarySurface = impl->bootstrapSurface_;
    impl->bootstrapSurface_ = VK_NULL_HANDLE;
    auto primaryTarget = impl->presentationOwner_->CreatePrimaryTarget(
        window,
        PresentationTargetDesc{
            .preferredPresentMode = config.preferredPresentMode,
            .pacingRole = PresentationPacingRole::PrimaryFramePacer,
            .transferSource = config.requireSwapchainTransferSrc,
            .debugName = "PrimaryPresentationTarget",
        },
        primarySurface);
    if (primaryTarget.IsErr()) {
        return Result<DeviceCreateResult>::Err(std::move(primaryTarget).TakeError());
    }
    const PresentationTargetHandle primaryHandle = primaryTarget.Unwrap();
    device->impl_ = std::move(impl);

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Device initialized successfully");
    std::unique_ptr<rhi::Device> rhiDevice = std::move(device);
    return Result<DeviceCreateResult>::Ok(DeviceCreateResult(std::move(rhiDevice), primaryHandle));
}

void Device::WaitIdle() noexcept {
    if (impl_ && impl_->device_ != VK_NULL_HANDLE) {
        impl_->frameExecutor_.WaitIdle();
    }
}

auto Device::WaitForFrameCompletion(FrameResourceContext context) -> Result<void> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    return impl_->frameExecutor_.WaitForFrameCompletion(context);
}

auto Device::GetLastSubmittedGpuProgress() const noexcept -> GpuProgressValue {
    return impl_ ? impl_->frameExecutor_.GetLastSubmittedGpuProgress() : GpuProgressValue{};
}

void Device::RetainFrameBatch(std::uint32_t slot, QueuePoint point) noexcept {
    impl_->frameExecutor_.RetainFrameBatch(slot, point);
}

auto Device::GetQueueTopology() const noexcept -> QueueTopology {
    return impl_ ? impl_->frameExecutor_.GetQueueTopology() : QueueTopology{};
}

auto Device::GetLastSubmittedFrontier() const noexcept -> GpuFrontier {
    return impl_ ? impl_->frameExecutor_.GetLastSubmittedFrontier() : GpuFrontier{};
}

auto Device::GetCompletedFrontier() const noexcept -> GpuFrontier {
    return impl_ ? impl_->frameExecutor_.GetCompletedFrontier() : GpuFrontier{};
}

auto Device::PollCompletedFrontier() -> Result<GpuFrontier> {
    if (!impl_)
        return Result<GpuFrontier>::Err(ErrorCode::NotInitialized, "Vulkan device not initialized",
                                        ErrorSubsystem::Rendering);
    return impl_->frameExecutor_.PollCompletedFrontier();
}

auto Device::AcquireQueueCommandList(GpuQueueClass channel) -> Result<rhi::CommandList*> {
    if (!impl_)
        return Result<rhi::CommandList*>::Err(
            ErrorCode::NotInitialized, "Vulkan device not initialized", ErrorSubsystem::Rendering);
    return impl_->frameExecutor_.AcquireQueueCommandList(channel);
}

auto Device::DiscardQueueCommandList(rhi::CommandList& list) -> Result<void> {
    if (!impl_)
        return Result<void>::Err(ErrorCode::NotInitialized, "Vulkan device not initialized",
                                 ErrorSubsystem::Rendering);
    return impl_->frameExecutor_.DiscardQueueCommandList(list);
}

auto Device::SubmitQueueBatch(GpuQueueClass channel, std::span<rhi::CommandList* const> lists,
                              std::span<const QueuePoint> waits)
    -> Result<SubmitQueueBatchOutcome> {
    if (!impl_)
        return Result<SubmitQueueBatchOutcome>::Err(
            ErrorCode::NotInitialized, "Vulkan device not initialized", ErrorSubsystem::Rendering);
    return impl_->frameExecutor_.SubmitQueueBatch(channel, lists, waits);
}

auto Device::GetCompletedGpuProgress() const noexcept -> GpuProgressValue {
    return impl_ ? impl_->frameExecutor_.GetCompletedGpuProgress() : GpuProgressValue{};
}

auto Device::IsGpuProgressRetired(GpuProgressValue value) const noexcept -> bool {
    return impl_ && impl_->frameExecutor_.IsGpuProgressRetired(value);
}

auto Device::IssueCompletedRetirementToken(GpuQueueClass queue, const char* debugName)
    -> Result<GpuRetirementToken> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<GpuRetirementToken>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                               duct::ErrorSubsystem::Rendering);
    }
    return impl_->frameExecutor_.IssueCompletedRetirementToken(queue, debugName);
}

auto Device::CaptureResourceLeakReport() const -> ResourceLeakReport {
    if (!impl_) {
        return {};
    }
    auto report = impl_->resourceManager_.CaptureResourceLeakReport();
    const auto& structures = impl_->accelerationStructures_;
    for (std::uint32_t index = 0; index < structures.size(); ++index) {
        const auto& record = structures[index];
        if (record.native == VK_NULL_HANDLE)
            continue;
        report.committedResources.push_back({
            .owner = "RHI/Vulkan",
            .handleKind = "AccelerationStructure",
            .debugName = record.debugName,
            .bytes = record.info.sizeBytes,
            .handleIndex = index,
            .handleGeneration = record.generation,
        });
    }
    return report;
}

auto Device::CaptureDescriptorHeapDiagnostics() const -> DescriptorHeapDiagnostics {
    DescriptorHeapDiagnostics diagnostics;
    diagnostics.diagnostic =
        "Vulkan uses bounded descriptor pools, not fixed D3D12-style descriptor heaps";
    return diagnostics;
}

auto Device::CaptureMemoryBudget() const -> GpuMemoryBudgetSnapshot {
    if (!impl_) {
        return MakeUnsupportedMemoryBudgetSnapshot(
            "Vulkan", "Vulkan memory budget sampling requires an initialized device");
    }
    return impl_->resourceManager_.CaptureMemoryBudget();
}

// ── GetFrameResourceContext ──────────────────────────────────────

auto Device::GetFrameResourceContext() const -> Result<FrameResourceContext> {
    if (!impl_) {
        return Result<FrameResourceContext>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->frameExecutor_.GetFrameResourceContext();
}

// ── BeginCommandList ──────────────────────────────────────────────

auto Device::BeginCommandList() -> Result<rhi::CommandList*> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<rhi::CommandList*>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                              duct::ErrorSubsystem::Rendering);
    }
    return impl_->frameExecutor_.BeginCommandList();
}

// ── Vulkan-specific accessors ───────────────────────────────────

VkDevice Device::GetVkDevice() const noexcept {
    return impl_ ? impl_->device_ : VK_NULL_HANDLE;
}

VkPhysicalDevice Device::GetVkPhysicalDevice() const noexcept {
    return impl_ ? impl_->physicalDevice_ : VK_NULL_HANDLE;
}

VkInstance Device::GetVkInstance() const noexcept {
    return impl_ ? impl_->instance_.Get() : VK_NULL_HANDLE;
}

auto Device::WorkQueueFamily(GpuQueueClass channel) const noexcept -> std::uint32_t {
    return impl_->frameExecutor_.WorkQueueFamily(channel);
}

std::uint32_t Device::GetGraphicsQueueFamily() const noexcept {
    return impl_ ? impl_->graphicsQueueFamily_ : 0;
}

auto Device::CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle> {
    if (!impl_) {
        return Result<BufferHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                         duct::ErrorSubsystem::Rendering);
    }
    if (HasAnyFlag(desc.usage, BufferUsage::AccelerationStructureBuildInput |
                                   BufferUsage::AccelerationStructureScratch) &&
        !GetFeatureProfile().supportsInlineRayQuery) {
        return Result<BufferHandle>::Err(ErrorCode::InvalidData,
                                         "Vulkan inline ray query is unavailable",
                                         ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.CreateBuffer(desc);
}

auto Device::GetPlacedBufferRequirements(const BufferDesc& desc, GpuMemoryDomain domain) const
    -> Result<PlacedResourceRequirements> {
    if (!impl_) {
        return Result<PlacedResourceRequirements>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.GetPlacedBufferRequirements(desc, domain);
}

auto Device::GetPlacedTextureRequirements(const TextureDesc& desc, GpuMemoryDomain domain) const
    -> Result<PlacedResourceRequirements> {
    if (!impl_) {
        return Result<PlacedResourceRequirements>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (desc.dimension == TextureDimension::Texture3D ||
        HasAnyFlag(desc.usage, TextureUsage::Storage)) {
        DUCT_TRY(ValidateImageFormat(impl_->physicalDevice_, desc,
                                     QueryTextureFormatSupport(desc.format),
                                     impl_->featureProfile_.limits.maxTexture3DDimension));
    }
    return impl_->resourceManager_.GetPlacedTextureRequirements(desc, domain);
}

auto Device::MergePlacedRequirements(std::span<const PlacedResourceRequirements> requirements) const
    -> Result<MergedBackingRequirement> {
    if (!impl_) {
        return Result<MergedBackingRequirement>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.MergePlacedRequirements(requirements);
}

auto Device::AllocateBackingBlock(const BackingBlockDesc& desc) -> Result<BackingBlockHandle> {
    if (!impl_) {
        return Result<BackingBlockHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                               duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.AllocateBackingBlock(desc);
}

void Device::ReleaseBackingBlock(BackingBlockHandle handle) noexcept {
    if (impl_) {
        impl_->resourceManager_.ReleaseBackingBlock(handle);
    }
}

auto Device::IsTextureReleased(TextureHandle handle) const noexcept -> bool {
    return impl_ && impl_->resourceManager_.IsTextureReleased(handle);
}

auto Device::IsBackingBlockReleased(BackingBlockHandle handle) const noexcept -> bool {
    return impl_ && impl_->resourceManager_.IsBackingBlockReleased(handle);
}

auto Device::CreatePlacedBuffer(const PlacedBufferDesc& desc) -> Result<BufferHandle> {
    if (!impl_) {
        return Result<BufferHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                         duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.CreatePlacedBuffer(desc);
}

auto Device::CreatePlacedTexture(const PlacedTextureDesc& desc) -> Result<TextureHandle> {
    if (!impl_) {
        return Result<TextureHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                          duct::ErrorSubsystem::Rendering);
    }
    if (FormatBlockLayout(desc.texture.format).compressed) {
        DUCT_TRY(ValidateTextureFormatSupport(desc.texture,
                                              QueryTextureFormatSupport(desc.texture.format)));
    }
    if (desc.texture.dimension == TextureDimension::Texture3D ||
        HasAnyFlag(desc.texture.usage, TextureUsage::Storage)) {
        DUCT_TRY(ValidateImageFormat(impl_->physicalDevice_, desc.texture,
                                     QueryTextureFormatSupport(desc.texture.format),
                                     impl_->featureProfile_.limits.maxTexture3DDimension));
    }
    return impl_->resourceManager_.CreatePlacedTexture(desc);
}

auto Device::IsBufferReleased(BufferHandle handle) const noexcept -> bool {
    return impl_ && impl_->resourceManager_.IsBufferReleased(handle);
}

void Device::DestroyBuffer(BufferHandle handle) noexcept {
    if (impl_) {
        if (handle.IsValid())
            impl_->frameExecutor_.ForgetPendingRelease(handle);
        impl_->resourceManager_.DestroyBuffer(handle);
    }
}

auto Device::GetBuffer(BufferHandle handle) -> Result<std::reference_wrapper<Buffer>> {
    if (!impl_) {
        return Result<std::reference_wrapper<Buffer>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.GetBuffer(handle);
}

// ── Shader module ────────────────────────────────────────────────

auto Device::QueryPipelineCacheIdentity() const -> Result<PipelineCacheIdentity> {
    if (!impl_)
        return Result<PipelineCacheIdentity>::Err(
            ErrorCode::NotInitialized, "Vulkan device not initialized", ErrorSubsystem::Rendering);
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(impl_->physicalDevice_, &properties);
    PipelineCacheIdentity identity{.backend = Backend::Vulkan,
                                   .vendorId = properties.vendorID,
                                   .deviceId = properties.deviceID,
                                   .driverVersion = properties.driverVersion,
                                   .backendProfileDigest = PipelineProfileDigest(
                                       impl_->featureProfile_, properties.apiVersion),
                                   .persistent = true};
    std::memcpy(identity.cacheUuid.data(), properties.pipelineCacheUUID, identity.cacheUuid.size());
    return Result<PipelineCacheIdentity>::Ok(std::move(identity));
}

auto Device::InitializePipelineCache(PipelineCacheSeed seed) -> Result<PipelineCacheInitReport> {
    DUCT_TRY_ASSIGN(auto identity, QueryPipelineCacheIdentity());
    return impl_->pipelineManager_.InitializePipelineCache(identity, std::move(seed));
}

auto Device::ExportPipelineCacheData() -> Result<PipelineCacheExport> {
    if (!impl_)
        return Result<PipelineCacheExport>::Err(
            ErrorCode::NotInitialized, "Vulkan device not initialized", ErrorSubsystem::Rendering);
    return impl_->pipelineManager_.ExportPipelineCacheData();
}

auto Device::GetPipelineCacheStats() const noexcept -> PipelineCacheStats {
    return impl_ ? impl_->pipelineManager_.CacheStats() : PipelineCacheStats{};
}

auto Device::CreateShaderModule(const ShaderModuleDesc& desc) -> Result<ShaderHandle> {
    if (!impl_) {
        return Result<ShaderHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                         duct::ErrorSubsystem::Rendering);
    }
    return impl_->pipelineManager_.CreateShaderModule(desc);
}

void Device::DestroyShaderModule(ShaderHandle handle) noexcept {
    if (impl_) {
        impl_->pipelineManager_.DestroyShaderModule(handle);
    }
}

auto Device::GetShaderModule(ShaderHandle handle) -> Result<std::reference_wrapper<ShaderModule>> {
    if (!impl_) {
        return Result<std::reference_wrapper<ShaderModule>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->pipelineManager_.GetShaderModule(handle);
}

// ── Pipeline layout ──────────────────────────────────────────────

auto Device::CreatePipelineLayout(const PipelineLayoutDesc& desc) -> Result<PipelineHandle> {
    if (!impl_) {
        return Result<PipelineHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                           duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY(impl_->descriptorBinder_.ValidateIndexedPipelineLimits(desc.bindGroupLayouts,
                                                                    impl_->physicalDevice_));
    DUCT_TRY_ASSIGN(auto images,
                    impl_->descriptorBinder_.CountStorageImages(desc.bindGroupLayouts));
    if (images > 0) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(impl_->physicalDevice_, &properties);
        const auto limit = std::min(properties.limits.maxPerStageDescriptorStorageImages,
                                    properties.limits.maxDescriptorSetStorageImages);
        if (images > limit) {
            return Result<PipelineHandle>::Err(
                ErrorCode::InvalidData,
                "Vulkan pipeline requests " + std::to_string(images) +
                    " Compute storage images; device limit is " + std::to_string(limit),
                ErrorSubsystem::Rendering);
        }
    }
    return impl_->pipelineManager_.CreatePipelineLayout(desc);
}

void Device::DestroyPipelineLayout(PipelineHandle handle) noexcept {
    if (impl_) {
        impl_->pipelineManager_.DestroyPipelineLayout(handle);
    }
}

auto Device::GetPipelineLayout(PipelineHandle handle)
    -> Result<std::reference_wrapper<PipelineLayout>> {
    if (!impl_) {
        return Result<std::reference_wrapper<PipelineLayout>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->pipelineManager_.GetPipelineLayout(handle);
}

// ── Graphics pipeline ─────────────────────────────────────────────

auto Device::CreateGraphicsPipeline(const GraphicsPipelineDesc& desc) -> Result<PipelineHandle> {
    if (!impl_) {
        return Result<PipelineHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                           duct::ErrorSubsystem::Rendering);
    }
    return impl_->pipelineManager_.CreateGraphicsPipeline(desc);
}

void Device::DestroyGraphicsPipeline(PipelineHandle handle) noexcept {
    if (impl_) {
        impl_->pipelineManager_.DestroyGraphicsPipeline(handle);
    }
}

auto Device::GetGraphicsPipeline(PipelineHandle handle)
    -> Result<std::reference_wrapper<GraphicsPipeline>> {
    if (!impl_) {
        return Result<std::reference_wrapper<GraphicsPipeline>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->pipelineManager_.GetGraphicsPipeline(handle);
}

auto Device::CreateComputePipeline(const ComputePipelineDesc& desc) -> Result<PipelineHandle> {
    if (!impl_) {
        return Result<PipelineHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                           duct::ErrorSubsystem::Rendering);
    }
    return impl_->pipelineManager_.CreateComputePipeline(desc);
}

void Device::ObservePipelineBind(PipelineHandle handle) noexcept {
    impl_->pipelineManager_.ObservePipelineBind(handle);
}

void Device::DestroyComputePipeline(PipelineHandle handle) noexcept {
    if (impl_) {
        impl_->pipelineManager_.DestroyComputePipeline(handle);
    }
}

auto Device::GetComputePipeline(PipelineHandle handle)
    -> Result<std::reference_wrapper<ComputePipeline>> {
    if (!impl_) {
        return Result<std::reference_wrapper<ComputePipeline>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->pipelineManager_.GetComputePipeline(handle);
}

// ── Buffer info / write / copy ──────────────────────────────────

auto Device::GetBufferInfo(BufferHandle handle) const -> Result<BufferInfo> {
    if (!impl_) {
        return Result<BufferInfo>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                       duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.GetBufferInfo(handle);
}

auto Device::WriteBuffer(BufferHandle handle, std::uint64_t offset, std::span<const std::byte> data)
    -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.WriteBuffer(handle, offset, data);
}

auto Device::CopyBuffer(BufferHandle src, BufferHandle dst, std::uint64_t srcOffset,
                        std::uint64_t dstOffset, std::uint64_t size) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    return impl_->copyService_.CopyBuffer(src, dst, srcOffset, dstOffset, size);
}

// ── CopyBufferToTexture ────────────────────────────────────────

auto Device::CopyBufferToTexture(BufferHandle src, TextureHandle dst,
                                 const BufferTextureCopyRegion& region) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    return impl_->copyService_.CopyBufferToTexture(src, dst, region);
}

auto Device::ExecuteBlockingCopyBatch(std::span<const BlockingCopyCommand> commands)
    -> Result<BlockingCopyBatchCompletion> {
    if (!impl_) {
        return Result<BlockingCopyBatchCompletion>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->copyService_.ExecuteBlockingCopyBatch(commands);
}

// ── ReadBuffer / CopyTextureToBuffer ───────────────────────────────

auto Device::ReadBuffer(BufferHandle handle, std::uint64_t offset, std::span<std::byte> dst)
    -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    return impl_->copyService_.ReadBuffer(handle, offset, dst);
}

auto Device::ReadCompletedBuffer(BufferHandle handle, std::uint64_t offset,
                                 std::span<std::byte> dst, const GpuRetirementToken& token)
    -> Result<void> {
    if (!impl_)
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 ErrorSubsystem::Rendering);
    if (IsDeviceLost())
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("ReadCompletedBuffer"),
                                 ErrorSubsystem::Rendering);
    if (!token.IsValid() || !IsFrontierRetired(token.frontier))
        return Result<void>::Err(ErrorCode::InvalidState, "Readback writer has not retired",
                                 ErrorSubsystem::Rendering);
    DUCT_TRY_ASSIGN(auto info, GetBufferInfo(handle));
    if (info.memoryUsage != MemoryUsage::GpuToCpu)
        return Result<void>::Err(ErrorCode::InvalidData, "Readback requires GpuToCpu buffer",
                                 ErrorSubsystem::Rendering);
    DUCT_TRY_ASSIGN(auto buffer, GetBuffer(handle));
    return buffer.get().Read(offset, dst);
}

auto Device::CopyTextureToBuffer(TextureHandle src, BufferHandle dst,
                                 const BufferTextureCopyRegion& region) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    return impl_->copyService_.CopyTextureToBuffer(src, dst, region);
}
// ── Texture ──────────────────────────────────────────────────────

auto Device::CreateTexture(const TextureDesc& desc) -> Result<TextureHandle> {
    if (!impl_) {
        return Result<TextureHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                          duct::ErrorSubsystem::Rendering);
    }
    if (FormatBlockLayout(desc.format).compressed) {
        DUCT_TRY(ValidateTextureFormatSupport(desc, QueryTextureFormatSupport(desc.format)));
    }
    if (desc.dimension == TextureDimension::Texture3D ||
        HasAnyFlag(desc.usage, TextureUsage::Storage)) {
        DUCT_TRY(ValidateImageFormat(impl_->physicalDevice_, desc,
                                     QueryTextureFormatSupport(desc.format),
                                     impl_->featureProfile_.limits.maxTexture3DDimension));
    }
    return impl_->resourceManager_.CreateTexture(desc);
}

void Device::DestroyTexture(TextureHandle handle) noexcept {
    if (impl_) {
        if (handle.IsValid())
            impl_->frameExecutor_.ForgetPendingRelease(handle);
        impl_->resourceManager_.DestroyTexture(handle);
    }
}

auto Device::GetTextureInfo(TextureHandle handle) const -> Result<TextureInfo> {
    if (!impl_) {
        return Result<TextureInfo>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                        duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.GetTextureInfo(handle);
}

auto Device::GetTexture(TextureHandle handle) -> Result<std::reference_wrapper<Texture>> {
    if (!impl_) {
        return Result<std::reference_wrapper<Texture>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.GetTexture(handle);
}

auto Device::GetTextureLayout(TextureHandle handle) const -> Result<VkImageLayout> {
    if (!impl_) {
        return Result<VkImageLayout>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                          duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.GetTextureLayout(handle);
}

void Device::SetTextureLayout(TextureHandle handle, VkImageLayout layout) noexcept {
    if (impl_) {
        impl_->resourceManager_.SetTextureLayout(handle, layout);
    }
}

// ── Sampler ──────────────────────────────────────────────────────

auto Device::CreateSampler(const SamplerDesc& desc) -> Result<SamplerHandle> {
    if (!impl_) {
        return Result<SamplerHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                          duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.CreateSampler(desc);
}

void Device::DestroySampler(SamplerHandle handle) noexcept {
    if (impl_) {
        impl_->resourceManager_.DestroySampler(handle);
    }
}

auto Device::GetSampler(SamplerHandle handle) -> Result<std::reference_wrapper<Sampler>> {
    if (!impl_) {
        return Result<std::reference_wrapper<Sampler>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->resourceManager_.GetSampler(handle);
}

// ── Bind group layout ────────────────────────────────────────────

auto Device::CreateBindGroupLayout(const BindGroupLayoutDesc& desc)
    -> Result<BindGroupLayoutHandle> {
    if (!impl_) {
        return Result<BindGroupLayoutHandle>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->descriptorBinder_.CreateBindGroupLayout(desc);
}

void Device::DestroyBindGroupLayout(BindGroupLayoutHandle handle) noexcept {
    if (impl_) {
        impl_->descriptorBinder_.DestroyBindGroupLayout(handle);
    }
}

auto Device::GetDescriptorLayout(BindGroupLayoutHandle handle)
    -> Result<std::reference_wrapper<DescriptorLayout>> {
    if (!impl_) {
        return Result<std::reference_wrapper<DescriptorLayout>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    return impl_->descriptorBinder_.GetDescriptorLayout(handle);
}

// ── Bind group allocation ─────────────────────────────────────

auto Device::AllocateBindGroup(BindGroupLayoutHandle layout) -> Result<BindGroupHandle> {
    if (!impl_) {
        return Result<BindGroupHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                            duct::ErrorSubsystem::Rendering);
    }
    return impl_->descriptorBinder_.AllocateBindGroup(layout);
}

auto Device::AllocateIndexedBindGroup(BindGroupLayoutHandle layout, std::uint32_t version)
    -> Result<BindGroupHandle> {
    if (!impl_) {
        return Result<BindGroupHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                            ErrorSubsystem::Rendering);
    }
    return impl_->descriptorBinder_.AllocateBindGroup(layout, version);
}

auto Device::SetIndexedBindGroupPublished(BindGroupHandle group, bool published) -> Result<void> {
    if (!impl_)
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 ErrorSubsystem::Rendering);
    return impl_->descriptorBinder_.SetIndexedBindGroupPublished(group, published);
}

void Device::FreeBindGroup(BindGroupHandle set) noexcept {
    if (impl_) {
        impl_->descriptorBinder_.FreeBindGroup(set);
    }
}

auto Device::GetDescriptorSet(BindGroupHandle handle) -> Result<VkDescriptorSet> {
    if (!impl_) {
        return Result<VkDescriptorSet>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                            duct::ErrorSubsystem::Rendering);
    }
    return impl_->descriptorBinder_.GetDescriptorSet(handle);
}

auto Device::ValidateBindGroupBinding(std::uint32_t groupIndex, PipelineHandle pipelineLayout,
                                      BindGroupHandle bindGroup) -> Result<VkDescriptorSet> {
    if (!impl_) {
        return Result<VkDescriptorSet>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                            duct::ErrorSubsystem::Rendering);
    }
    return impl_->pipelineManager_.GetPipelineLayoutBindGroupLayouts(pipelineLayout)
        .AndThen([&](auto slot) {
            return impl_->descriptorBinder_.ValidateBindGroupBinding(groupIndex, slot.get(),
                                                                     bindGroup);
        });
}

// ── UpdateBindGroup ───────────────────────────────────────────

auto Device::UpdateBindGroup(std::span<const BindGroupWrite> writes) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    return impl_->descriptorBinder_.UpdateBindGroup(writes);
}

} // namespace duct::rhi::vulkan
