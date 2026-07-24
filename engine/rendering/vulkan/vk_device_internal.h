#pragma once

#include "vk_common.h"
#include "vk_copy_service.h"
#include "vk_descriptor_binder.h"
#include "vk_device.h"
#include "vk_frame_executor.h"
#include "vk_instance.h"
#include "vk_physical_device.h"
#include "vk_pipeline_manager.h"
#include "vk_resource_manager.h"
#include "vk_swapchain.h"

#include "engine/rendering/rhi/presentation_target_registry_internal.h"
#include "engine/rendering/rhi/presentation_target_retirement_internal.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace duct::rhi::vulkan {

namespace device_detail {

[[nodiscard]] inline auto FromVkSwapchainFormat(VkFormat format) noexcept -> Format {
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

[[nodiscard]] inline auto BuildBindlessFeatureSupport(const PhysicalDeviceInfo& info) noexcept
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

[[nodiscard]] inline auto
SupportsVulkanBindlessBaseline(const VulkanBindlessFeatureSupport& support) -> bool {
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

[[nodiscard]] inline auto FromVkPresentMode(VkPresentModeKHR mode) noexcept -> PresentMode {
    switch (mode) {
    case VK_PRESENT_MODE_MAILBOX_KHR:
        return PresentMode::Mailbox;
    case VK_PRESENT_MODE_IMMEDIATE_KHR:
        return PresentMode::Immediate;
    case VK_PRESENT_MODE_FIFO_KHR:
    default:
        return PresentMode::Fifo;
    }
}

[[nodiscard]] inline auto VulkanInstanceExtensionSupported(const char* extensionName)
    -> Result<bool> {
    std::uint32_t count = 0;
    VkResult result = vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
    if (result != VK_SUCCESS) {
        return Result<bool>::Err(
            MakeVkError("vkEnumerateInstanceExtensionProperties(count)", result));
    }
    std::vector<VkExtensionProperties> extensions(count);
    result = vkEnumerateInstanceExtensionProperties(nullptr, &count, extensions.data());
    if (result != VK_SUCCESS) {
        return Result<bool>::Err(
            MakeVkError("vkEnumerateInstanceExtensionProperties(list)", result));
    }
    return Result<bool>::Ok(std::any_of(
        extensions.begin(), extensions.end(), [extensionName](const VkExtensionProperties& item) {
            return std::strcmp(item.extensionName, extensionName) == 0;
        }));
}

[[nodiscard]] constexpr auto ToBackendTarget(PresentationTargetHandle handle) noexcept
    -> ::duct::rhi::detail::BackendPresentationTargetHandle {
    return {.index = handle.index, .generation = handle.generation};
}

[[nodiscard]] inline auto
ToPublicTarget(::duct::rhi::detail::BackendPresentationTargetHandle handle) noexcept
    -> PresentationTargetHandle {
    return {handle.index, handle.generation};
}

[[nodiscard]] constexpr auto ToBackendPacingRole(PresentationPacingRole role) noexcept
    -> ::duct::rhi::detail::BackendPresentationTargetPacingRole {
    return role == PresentationPacingRole::PrimaryFramePacer
               ? ::duct::rhi::detail::BackendPresentationTargetPacingRole::PrimaryFramePacer
               : ::duct::rhi::detail::BackendPresentationTargetPacingRole::Follower;
}

[[nodiscard]] constexpr auto
ToPublicPacingRole(::duct::rhi::detail::BackendPresentationTargetPacingRole role) noexcept
    -> PresentationPacingRole {
    return role == ::duct::rhi::detail::BackendPresentationTargetPacingRole::PrimaryFramePacer
               ? PresentationPacingRole::PrimaryFramePacer
               : PresentationPacingRole::Follower;
}

struct PresentationTargetHandleHasher {
    [[nodiscard]] auto operator()(PresentationTargetHandle handle) const noexcept -> std::size_t {
        return Hash(handle);
    }
};

inline constexpr std::uint32_t kMaxOutstandingPresentationRetirements = 64;
inline constexpr std::uint32_t kMaxPresentFencesPerTarget = 64;

struct VulkanPresentationGeneration {
    std::optional<VulkanSwapchain> swapchain;
    std::vector<VkFence> presentFences;
    std::vector<std::uint8_t> presentFencePending;
    GpuProgressValue lastGpuProgress{};
    std::uint64_t lastPresentSerial = 0;
    bool hasQueuedPresent = false;
    bool presentCompletionObserved = false;
};

struct VulkanPresentationRecord {
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    std::unique_ptr<VulkanPresentationGeneration> activeGeneration;
    std::uint32_t pendingWidth = 0;
    std::uint32_t pendingHeight = 0;
    std::uint32_t retiredGenerationCount = 0;
    bool extentChanged = false;
    bool acquireWasSuboptimal = false;
    bool transferSource = false;
};

struct VulkanPresentationRetirementRecord {
    ::duct::rhi::detail::BackendPresentationTargetRetirementKey key{};
    ::duct::rhi::detail::BackendPresentationRetirementId retirementId{};
    ::duct::rhi::detail::BackendPresentationWsiRetirementMode wsiMode =
        ::duct::rhi::detail::BackendPresentationWsiRetirementMode::AlreadyComplete;
    std::uint64_t wsiCompletionIdentity = 0;
    bool retired = false;
};

struct VulkanRetiredGenerationRecord {
    ::duct::rhi::detail::BackendPresentationRetirementId retirementId{};
    PresentationTargetHandle owner{};
    std::unique_ptr<VulkanPresentationGeneration> generation;
    ::duct::rhi::detail::BackendPresentationWsiRetirementMode wsiMode =
        ::duct::rhi::detail::BackendPresentationWsiRetirementMode::AlreadyComplete;
    std::uint64_t wsiCompletionIdentity = 0;
};

} // namespace device_detail

struct VulkanDevice::Impl {
    ~Impl();

    void Destroy() noexcept;

    VulkanInstance instance_;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    VkQueue presentQueue_ = VK_NULL_HANDLE;
    std::uint32_t graphicsQueueFamily_ = 0;
    std::uint32_t presentQueueFamily_ = 0;
    VkSurfaceKHR bootstrapSurface_ = VK_NULL_HANDLE;

    Format preferredDepthFormat_ = Format::Undefined;

    RHIFeatureProfile featureProfile_{};
    DeviceLostObserverRegistry deviceLostObservers_{};

    VulkanFrameExecutor frameExecutor_;
    VulkanResourceManager resourceManager_;
    VulkanDescriptorBinder descriptorBinder_;
    VulkanPipelineManager pipelineManager_;
    VulkanCopyService copyService_;

    ::duct::rhi::detail::BackendPresentationTargetRegistry presentationTargetRegistry_;
    std::optional<::duct::rhi::detail::BackendPresentationResourceRetirementTracker>
        presentationRetirementTracker_;
    std::vector<device_detail::VulkanPresentationRecord> presentationTargets_;
    std::vector<device_detail::VulkanPresentationRetirementRecord> presentationRetirementRecords_;
    std::vector<device_detail::VulkanRetiredGenerationRecord> retiredGenerationRecords_;
    PresentationTargetHandle primaryPresentationTarget_{};
    std::vector<PresentationTargetHandle> activePresentationTargets_;
    std::unordered_map<PresentationTargetHandle, std::uint32_t,
                       device_detail::PresentationTargetHandleHasher>
        activePresentFenceIndices_;
    std::uint64_t activePresentationBatchSerial_ = 0;
    std::uint64_t nextPresentationBatchSerial_ = 1;
    std::uint64_t nextPresentSerial_ = 1;
    std::uint32_t maxFramesInFlight_ = 1;
    bool presentFenceEnabled_ = false;

    [[nodiscard]] auto CreatePresentationTargetRecord(const platform::Window& window,
                                                      const PresentationTargetDesc& desc,
                                                      bool allowPrimary,
                                                      VkSurfaceKHR existingSurface = VK_NULL_HANDLE)
        -> Result<PresentationTargetHandle>;
    [[nodiscard]] auto ResolvePresentationRecord(PresentationTargetHandle handle,
                                                 const char* operation)
        -> Result<std::reference_wrapper<device_detail::VulkanPresentationRecord>>;
    [[nodiscard]] auto ResolvePresentationOwnerRecord(PresentationTargetHandle handle,
                                                      const char* operation)
        -> Result<std::reference_wrapper<device_detail::VulkanPresentationRecord>>;
    [[nodiscard]] auto ResolveActivePresentationRecord(PresentationTargetHandle handle,
                                                       const char* operation)
        -> Result<std::reference_wrapper<device_detail::VulkanPresentationRecord>>;
    [[nodiscard]] auto IsAcquiredInActiveBatch(PresentationTargetHandle handle) const noexcept
        -> bool;
    void ClearActivePresentationBatch() noexcept;
    [[nodiscard]] auto RecreatePresentationTarget(PresentationTargetHandle owner,
                                                  device_detail::VulkanPresentationRecord& record,
                                                  const char* operation) -> Result<void>;
    [[nodiscard]] auto PresentActiveTargets(GpuProgressValue submittedProgress)
        -> Result<std::vector<PresentationTargetSubmitOutcome>>;
    [[nodiscard]] auto SelectPresentFence(device_detail::VulkanPresentationGeneration& generation)
        -> Result<std::optional<std::uint32_t>>;
    [[nodiscard]] auto CreatePresentFences(device_detail::VulkanPresentationGeneration& generation)
        -> Result<void>;
    void DestroyPresentFences(device_detail::VulkanPresentationGeneration& generation) noexcept;

    void RecordDeviceLost(std::string message);
    void RecordVkFailure(const char* operation, VkResult result);
    [[nodiscard]] auto DeviceLostMessage(const char* operation) const -> std::string;
};

} // namespace duct::rhi::vulkan
