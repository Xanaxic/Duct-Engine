#include "vk_device.h"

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

        copyService_.Shutdown();
        pipelineManager_.Shutdown();
        descriptorBinder_.Shutdown();
        resourceManager_.Shutdown();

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
    VulkanCopyService copyService_;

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
        return Result<std::unique_ptr<VulkanDevice>>::Err(std::move(instanceResult).TakeError());
    }
    impl->instance_ = std::move(instanceResult).Unwrap();

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Vulkan instance created");

    // ── Create surface ──────────────────────────────────────────
    auto surfaceResult = platform::CreateVulkanSurface(impl->instance_.Get(), window);
    if (surfaceResult.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(std::move(surfaceResult).TakeError());
    }
    impl->surface_ = surfaceResult.Unwrap();
    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Vulkan surface created");

    // ── Select physical device ──────────────────────────────────
    auto physicalDeviceResult =
        SelectPhysicalDevice(impl->instance_.Get(), impl->surface_, adapter);
    if (physicalDeviceResult.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            std::move(physicalDeviceResult).TakeError());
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
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            std::move(resourceManagerInit).TakeError());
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
            std::move(descriptorBinderInit).TakeError());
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
            std::move(pipelineManagerInit).TakeError());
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
        return Result<std::unique_ptr<VulkanDevice>>::Err(std::move(copyServiceInit).TakeError());
    }

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Logical device created");

    // ── Get window framebuffer size ─────────────────────────────
    auto framebufferSize = window.GetFramebufferSize();
    if (framebufferSize.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(std::move(framebufferSize).TakeError());
    }
    auto [fbWidth, fbHeight] = framebufferSize.Unwrap();

    // ── Create swapchain ────────────────────────────────────────
    auto swapchainResult = VulkanSwapchain::Create(
        impl->physicalDevice_, impl->device_, impl->surface_, impl->graphicsQueueFamily_,
        impl->presentQueueFamily_, requestedFramesInFlight, config.preferredPresentMode, fbWidth,
        fbHeight, config.requireSwapchainTransferSrc);

    if (swapchainResult.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(std::move(swapchainResult).TakeError());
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
        return Result<std::unique_ptr<VulkanDevice>>::Err(std::move(frameExecutorInit).TakeError());
    }
    device->impl_ = std::move(impl);

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "VulkanDevice initialized successfully");
    return Result<std::unique_ptr<VulkanDevice>>::Ok(std::move(device));
}

// ── BeginFrame ──────────────────────────────────────────────────

auto VulkanDevice::BeginFrame() -> Result<void> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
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

auto VulkanDevice::SubmitAndPresent(RHICommandList& cmdList) -> Result<RhiSubmitAndPresentOutcome> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<RhiSubmitAndPresentOutcome>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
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
        return Result<std::reference_wrapper<const RHISwapchain>>::Err(
            ErrorCode::NotInitialized, "Swapchain not available", duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<std::reference_wrapper<const RHISwapchain>>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetSwapchain"),
            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<const RHISwapchain>>::Ok(std::cref(*impl_->rhiSwapchain_));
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
    if (!impl_ || !impl_->swapchain_) {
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

VkFormat VulkanDevice::GetSwapchainFormat() const noexcept {
    return (impl_ && impl_->swapchain_) ? impl_->swapchain_->GetFormat() : VK_FORMAT_UNDEFINED;
}

// ── Resource creation ────────────────────────────────────────────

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
