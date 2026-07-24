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

namespace {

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

[[nodiscard]] auto FromVkPresentMode(VkPresentModeKHR mode) noexcept -> PresentMode {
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

[[nodiscard]] auto VulkanInstanceExtensionSupported(const char* extensionName) -> Result<bool> {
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

[[nodiscard]] auto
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

constexpr std::uint32_t kMaxOutstandingPresentationRetirements = 64;
constexpr std::uint32_t kMaxPresentFencesPerTarget = 64;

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

} // namespace

// ── VulkanDevice::Impl ──────────────────────────────────────────

struct VulkanDevice::Impl {
    ~Impl() { Destroy(); }

    void Destroy() noexcept {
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

    VulkanInstance instance_;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    VkQueue presentQueue_ = VK_NULL_HANDLE;
    std::uint32_t graphicsQueueFamily_ = 0;
    std::uint32_t presentQueueFamily_ = 0;
    VkSurfaceKHR bootstrapSurface_ = VK_NULL_HANDLE;

    // Depth attachment format selected during physical device probing.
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
    std::vector<VulkanPresentationRecord> presentationTargets_;
    std::vector<VulkanPresentationRetirementRecord> presentationRetirementRecords_;
    std::vector<VulkanRetiredGenerationRecord> retiredGenerationRecords_;
    PresentationTargetHandle primaryPresentationTarget_{};
    std::vector<PresentationTargetHandle> activePresentationTargets_;
    std::unordered_map<PresentationTargetHandle, std::uint32_t, PresentationTargetHandleHasher>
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
        -> Result<std::reference_wrapper<VulkanPresentationRecord>>;
    [[nodiscard]] auto ResolvePresentationOwnerRecord(PresentationTargetHandle handle,
                                                      const char* operation)
        -> Result<std::reference_wrapper<VulkanPresentationRecord>>;
    [[nodiscard]] auto ResolveActivePresentationRecord(PresentationTargetHandle handle,
                                                       const char* operation)
        -> Result<std::reference_wrapper<VulkanPresentationRecord>>;
    [[nodiscard]] auto IsAcquiredInActiveBatch(PresentationTargetHandle handle) const noexcept
        -> bool;
    void ClearActivePresentationBatch() noexcept;
    [[nodiscard]] auto RecreatePresentationTarget(PresentationTargetHandle owner,
                                                  VulkanPresentationRecord& record,
                                                  const char* operation) -> Result<void>;
    [[nodiscard]] auto PresentActiveTargets(GpuProgressValue submittedProgress)
        -> Result<std::vector<PresentationTargetSubmitOutcome>>;
    [[nodiscard]] auto SelectPresentFence(VulkanPresentationGeneration& generation)
        -> Result<std::optional<std::uint32_t>>;
    [[nodiscard]] auto CreatePresentFences(VulkanPresentationGeneration& generation)
        -> Result<void>;
    void DestroyPresentFences(VulkanPresentationGeneration& generation) noexcept;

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

auto VulkanDevice::Impl::CreatePresentFences(VulkanPresentationGeneration& generation)
    -> Result<void> {
    if (!presentFenceEnabled_) {
        return Result<void>::Ok();
    }
    if (!generation.swapchain.has_value() || generation.swapchain->GetImageCount() == 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "CreatePresentFences requires a live Vulkan swapchain",
                                 ErrorSubsystem::Rendering);
    }
    const std::uint32_t initialFenceCount = generation.swapchain->GetImageCount();
    if (initialFenceCount > kMaxPresentFencesPerTarget) {
        return Result<void>::Err(
            ErrorCode::PoolExhausted,
            "Vulkan presentation image count exceeds the target-local presentation fence budget",
            ErrorSubsystem::Rendering);
    }
    generation.presentFences.reserve(kMaxPresentFencesPerTarget);
    generation.presentFencePending.reserve(kMaxPresentFencesPerTarget);
    generation.presentFences.assign(initialFenceCount, VK_NULL_HANDLE);
    generation.presentFencePending.assign(initialFenceCount, false);
    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    for (VkFence& fence : generation.presentFences) {
        const VkResult result = vkCreateFence(device_, &fenceInfo, nullptr, &fence);
        if (result != VK_SUCCESS) {
            DestroyPresentFences(generation);
            RecordVkFailure("vkCreateFence(presentation)", result);
            return Result<void>::Err(MakeVkError("vkCreateFence(presentation)", result));
        }
    }
    return Result<void>::Ok();
}

void VulkanDevice::Impl::DestroyPresentFences(VulkanPresentationGeneration& generation) noexcept {
    if (device_ != VK_NULL_HANDLE) {
        for (VkFence fence : generation.presentFences) {
            if (fence != VK_NULL_HANDLE) {
                vkDestroyFence(device_, fence, nullptr);
            }
        }
    }
    generation.presentFences.clear();
    generation.presentFencePending.clear();
}

auto VulkanDevice::Impl::CreatePresentationTargetRecord(const platform::Window& window,
                                                        const PresentationTargetDesc& desc,
                                                        bool allowPrimary,
                                                        VkSurfaceKHR existingSurface)
    -> Result<PresentationTargetHandle> {
    if (desc.pacingRole == PresentationPacingRole::PrimaryFramePacer && !allowPrimary) {
        return Result<PresentationTargetHandle>::Err(
            ErrorCode::InvalidData,
            "CreatePresentationTarget accepts only Follower; the primary is factory-owned",
            ErrorSubsystem::Rendering);
    }
    auto reserved = presentationTargetRegistry_.ReserveCreation(
        window.Id(), ToBackendPacingRole(desc.pacingRole), desc.debugName);
    if (reserved.IsErr()) {
        return Result<PresentationTargetHandle>::Err(std::move(reserved).TakeError());
    }
    const auto backendHandle = reserved.Unwrap();
    const PresentationTargetHandle publicHandle = ToPublicTarget(backendHandle);
    VulkanPresentationRecord nativeRecord{};
    nativeRecord.surface = existingSurface;

    auto rollback = [&](Error root) -> Result<PresentationTargetHandle> {
        if (nativeRecord.activeGeneration != nullptr) {
            DestroyPresentFences(*nativeRecord.activeGeneration);
            nativeRecord.activeGeneration.reset();
        }
        if (nativeRecord.surface != VK_NULL_HANDLE && instance_.Get() != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(instance_.Get(), nativeRecord.surface, nullptr);
            nativeRecord.surface = VK_NULL_HANDLE;
        }
        auto identityRollback = presentationTargetRegistry_.RollbackCreation(backendHandle);
        if (identityRollback.IsErr()) {
            root = std::move(root).WithRelated(std::move(identityRollback)
                                                   .TakeError()
                                                   .WithContext("rolling back target identity"));
        }
        return Result<PresentationTargetHandle>::Err(std::move(root));
    };

    if (nativeRecord.surface == VK_NULL_HANDLE) {
        auto surfaceResult = platform::CreateVulkanSurface(instance_.Get(), window);
        if (surfaceResult.IsErr()) {
            return rollback(std::move(surfaceResult).TakeError());
        }
        nativeRecord.surface = surfaceResult.Unwrap();
    }

    VkBool32 supportsPresent = VK_FALSE;
    const VkResult supportResult = vkGetPhysicalDeviceSurfaceSupportKHR(
        physicalDevice_, presentQueueFamily_, nativeRecord.surface, &supportsPresent);
    if (supportResult != VK_SUCCESS) {
        return rollback(MakeVkError("vkGetPhysicalDeviceSurfaceSupportKHR", supportResult));
    }
    if (supportsPresent != VK_TRUE) {
        return rollback(Error(ErrorCode::BackendFailure,
                              "Selected Vulkan present queue cannot present to this window",
                              ErrorSubsystem::Rendering));
    }

    auto framebufferSize = window.GetFramebufferSize();
    if (framebufferSize.IsErr()) {
        return rollback(std::move(framebufferSize).TakeError());
    }
    const auto [width, height] = framebufferSize.Unwrap();
    if (width == 0 || height == 0) {
        return rollback(Error(ErrorCode::SwapchainCreationFailed,
                              "Cannot create a Vulkan presentation target at zero extent",
                              ErrorSubsystem::Rendering));
    }
    auto swapchainResult = VulkanSwapchain::Create(
        physicalDevice_, device_, nativeRecord.surface, graphicsQueueFamily_, presentQueueFamily_,
        maxFramesInFlight_, desc.preferredPresentMode, width, height, desc.transferSource,
        maxFramesInFlight_);
    if (swapchainResult.IsErr()) {
        return rollback(std::move(swapchainResult).TakeError());
    }
    nativeRecord.activeGeneration = std::make_unique<VulkanPresentationGeneration>();
    nativeRecord.activeGeneration->swapchain.emplace(std::move(swapchainResult).Unwrap());
    nativeRecord.transferSource = desc.transferSource;
    auto fences = CreatePresentFences(*nativeRecord.activeGeneration);
    if (fences.IsErr()) {
        return rollback(std::move(fences).TakeError());
    }

    if (presentationTargets_.size() <= publicHandle.index) {
        presentationTargets_.resize(static_cast<std::size_t>(publicHandle.index) + 1U);
    }
    presentationTargets_[publicHandle.index] = std::move(nativeRecord);
    auto committed = presentationTargetRegistry_.CommitCreation(backendHandle);
    if (committed.IsErr()) {
        auto& stored = presentationTargets_[publicHandle.index];
        if (stored.activeGeneration != nullptr) {
            DestroyPresentFences(*stored.activeGeneration);
            stored.activeGeneration.reset();
        }
        if (stored.surface != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(instance_.Get(), stored.surface, nullptr);
        }
        stored = {};
        auto rolledBack = presentationTargetRegistry_.RollbackCreation(backendHandle);
        Error failure = std::move(committed).TakeError();
        if (rolledBack.IsErr()) {
            failure = std::move(failure).WithRelated(std::move(rolledBack).TakeError());
        }
        return Result<PresentationTargetHandle>::Err(std::move(failure));
    }
    if (desc.pacingRole == PresentationPacingRole::PrimaryFramePacer) {
        primaryPresentationTarget_ = publicHandle;
    }
    return Result<PresentationTargetHandle>::Ok(publicHandle);
}

auto VulkanDevice::Impl::ResolvePresentationRecord(PresentationTargetHandle handle,
                                                   const char* operation)
    -> Result<std::reference_wrapper<VulkanPresentationRecord>> {
    auto owner = ResolvePresentationOwnerRecord(handle, operation);
    if (owner.IsErr()) {
        return owner;
    }
    if (owner.Unwrap().get().activeGeneration == nullptr ||
        !owner.Unwrap().get().activeGeneration->swapchain.has_value()) {
        return Result<std::reference_wrapper<VulkanPresentationRecord>>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": presentation target has no active Vulkan generation",
            ErrorSubsystem::Rendering);
    }
    return owner;
}

auto VulkanDevice::Impl::ResolvePresentationOwnerRecord(PresentationTargetHandle handle,
                                                        const char* operation)
    -> Result<std::reference_wrapper<VulkanPresentationRecord>> {
    auto identity = presentationTargetRegistry_.ResolveLive(ToBackendTarget(handle), operation);
    if (identity.IsErr()) {
        return Result<std::reference_wrapper<VulkanPresentationRecord>>::Err(
            std::move(identity).TakeError());
    }
    if (handle.index >= presentationTargets_.size() ||
        presentationTargets_[handle.index].surface == VK_NULL_HANDLE) {
        return Result<std::reference_wrapper<VulkanPresentationRecord>>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": presentation identity has no native Vulkan target",
            ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<VulkanPresentationRecord>>::Ok(
        std::ref(presentationTargets_[handle.index]));
}

auto VulkanDevice::Impl::ResolveActivePresentationRecord(PresentationTargetHandle handle,
                                                         const char* operation)
    -> Result<std::reference_wrapper<VulkanPresentationRecord>> {
    if (!IsAcquiredInActiveBatch(handle)) {
        return Result<std::reference_wrapper<VulkanPresentationRecord>>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": target was not acquired by the active batch",
            ErrorSubsystem::Rendering);
    }
    return ResolvePresentationRecord(handle, operation);
}

auto VulkanDevice::Impl::IsAcquiredInActiveBatch(PresentationTargetHandle handle) const noexcept
    -> bool {
    return activePresentationBatchSerial_ != 0 &&
           std::find(activePresentationTargets_.begin(), activePresentationTargets_.end(),
                     handle) != activePresentationTargets_.end();
}

void VulkanDevice::Impl::ClearActivePresentationBatch() noexcept {
    activePresentationTargets_.clear();
    activePresentFenceIndices_.clear();
    activePresentationBatchSerial_ = 0;
}

auto VulkanDevice::Impl::SelectPresentFence(VulkanPresentationGeneration& generation)
    -> Result<std::optional<std::uint32_t>> {
    if (!presentFenceEnabled_) {
        return Result<std::optional<std::uint32_t>>::Ok(std::nullopt);
    }
    if (generation.presentFences.empty() ||
        generation.presentFences.size() != generation.presentFencePending.size()) {
        return Result<std::optional<std::uint32_t>>::Err(
            ErrorCode::InvalidState, "Vulkan presentation fence pool storage is inconsistent",
            ErrorSubsystem::Rendering);
    }

    std::vector<VkResult> statuses(generation.presentFences.size(), VK_NOT_READY);
    for (std::size_t index = 0; index < generation.presentFences.size(); ++index) {
        const VkFence fence = generation.presentFences[index];
        if (fence == VK_NULL_HANDLE) {
            return Result<std::optional<std::uint32_t>>::Err(
                ErrorCode::InvalidState, "Vulkan presentation fence pool contains a null fence",
                ErrorSubsystem::Rendering);
        }
        if (!generation.presentFencePending[index]) {
            continue;
        }
        statuses[index] = vkGetFenceStatus(device_, fence);
        if (statuses[index] != VK_SUCCESS && statuses[index] != VK_NOT_READY) {
            RecordVkFailure("vkGetFenceStatus(presentation pool)", statuses[index]);
            return Result<std::optional<std::uint32_t>>::Err(
                MakeVkError("vkGetFenceStatus(presentation pool)", statuses[index]));
        }
    }

    const std::uint32_t fenceBudget = std::max(
        kMaxPresentFencesPerTarget, static_cast<std::uint32_t>(generation.presentFences.size()));
    const auto selection =
        detail::SelectVulkanPresentFence(generation.presentFencePending, statuses, fenceBudget);
    switch (selection.disposition) {
    case detail::VulkanPresentFenceSelectionDisposition::Ready:
        break;
    case detail::VulkanPresentFenceSelectionDisposition::Grow: {
        VkFenceCreateInfo fenceInfo{};
        fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        VkFence fence = VK_NULL_HANDLE;
        const VkResult createResult = vkCreateFence(device_, &fenceInfo, nullptr, &fence);
        if (createResult != VK_SUCCESS) {
            RecordVkFailure("vkCreateFence(presentation pool growth)", createResult);
            return Result<std::optional<std::uint32_t>>::Err(
                MakeVkError("vkCreateFence(presentation pool growth)", createResult));
        }
        generation.presentFences.push_back(fence);
        generation.presentFencePending.push_back(false);
        DUCT_LOG_INFO(log::Category{"Vulkan"},
                      "Grew target-local presentation fence pool to %zu (budget=%u)",
                      generation.presentFences.size(), fenceBudget);
        break;
    }
    case detail::VulkanPresentFenceSelectionDisposition::Busy:
        return Result<std::optional<std::uint32_t>>::Ok(std::nullopt);
    case detail::VulkanPresentFenceSelectionDisposition::Failed:
        RecordVkFailure("vkGetFenceStatus(presentation pool)", selection.nativeResult);
        return Result<std::optional<std::uint32_t>>::Err(
            MakeVkError("vkGetFenceStatus(presentation pool)", selection.nativeResult));
    case detail::VulkanPresentFenceSelectionDisposition::Invalid:
        return Result<std::optional<std::uint32_t>>::Err(
            ErrorCode::InvalidState, "Vulkan presentation fence pool selection is invalid",
            ErrorSubsystem::Rendering);
    }

    if (selection.index >= generation.presentFences.size()) {
        return Result<std::optional<std::uint32_t>>::Err(
            ErrorCode::InvalidState, "Vulkan presentation fence selection is outside the pool",
            ErrorSubsystem::Rendering);
    }
    if (selection.requiresReset) {
        const VkFence fence = generation.presentFences[selection.index];
        const VkResult reset = vkResetFences(device_, 1, &fence);
        if (reset != VK_SUCCESS) {
            RecordVkFailure("vkResetFences(presentation pool)", reset);
            return Result<std::optional<std::uint32_t>>::Err(
                MakeVkError("vkResetFences(presentation pool)", reset));
        }
        generation.presentFencePending[selection.index] = false;
    }
    return Result<std::optional<std::uint32_t>>::Ok(selection.index);
}

auto VulkanDevice::Impl::RecreatePresentationTarget(PresentationTargetHandle owner,
                                                    VulkanPresentationRecord& record,
                                                    const char* operation) -> Result<void> {
    if (record.activeGeneration == nullptr || !record.activeGeneration->swapchain.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 std::string(operation) +
                                     ": Vulkan target has no active generation to replace",
                                 ErrorSubsystem::Rendering);
    }
    auto& active = *record.activeGeneration;
    if (!record.extentChanged && !active.swapchain->NeedsRecreation()) {
        return Result<void>::Ok();
    }
    const std::uint32_t width =
        record.extentChanged ? record.pendingWidth : active.swapchain->GetExtent().width;
    const std::uint32_t height =
        record.extentChanged ? record.pendingHeight : active.swapchain->GetExtent().height;
    if (width == 0 || height == 0) {
        record.extentChanged = true;
        record.pendingWidth = width;
        record.pendingHeight = height;
        return Result<void>::Ok();
    }

    auto wsiMode = ::duct::rhi::detail::BackendPresentationWsiRetirementMode::AlreadyComplete;
    std::uint64_t wsiCompletionIdentity = 0;
    if (active.hasQueuedPresent) {
        if (presentFenceEnabled_) {
            if (active.presentFences.empty() ||
                active.presentFences.size() != active.presentFencePending.size()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         std::string(operation) +
                                             ": Vulkan presentation fence pool is inconsistent",
                                         ErrorSubsystem::Rendering);
            }
            if (std::any_of(active.presentFencePending.begin(), active.presentFencePending.end(),
                            [](std::uint8_t pending) { return pending != 0; })) {
                if (active.lastPresentSerial == 0) {
                    return Result<void>::Err(
                        ErrorCode::InvalidState,
                        std::string(operation) +
                            ": pollable Vulkan generation has no completion identity",
                        ErrorSubsystem::Rendering);
                }
                wsiMode =
                    ::duct::rhi::detail::BackendPresentationWsiRetirementMode::PollableCompletion;
                wsiCompletionIdentity = active.lastPresentSerial;
            }
        } else {
            wsiMode =
                ::duct::rhi::detail::BackendPresentationWsiRetirementMode::SharedPresentQueueDrain;
        }
    }

    std::unique_ptr<VulkanPresentationGeneration> nextGeneration;
    try {
        nextGeneration = std::make_unique<VulkanPresentationGeneration>();
        nextGeneration->presentFences.reserve(kMaxPresentFencesPerTarget);
        nextGeneration->presentFencePending.reserve(kMaxPresentFencesPerTarget);
    } catch (const std::bad_alloc&) {
        return Result<void>::Err(
            ErrorCode::PoolExhausted,
            "Vulkan replacement generation storage allocation failed before native creation",
            ErrorSubsystem::Rendering);
    }

    auto reservation = presentationRetirementTracker_->Reserve(
        ::duct::rhi::detail::BackendPresentationResourceRetirementRequest{
            .lastGpuProgress = active.lastGpuProgress,
            .wsiMode = wsiMode,
            .wsiCompletionIdentity = wsiCompletionIdentity,
        });
    if (reservation.IsErr()) {
        return Result<void>::Err(std::move(reservation).TakeError());
    }
    const auto retirementId = reservation.Unwrap();
    auto cancelReservation = [&](Error error) -> Result<void> {
        auto cancelled = presentationRetirementTracker_->CancelReservation(retirementId);
        if (cancelled.IsErr()) {
            error = std::move(error).WithRelated(std::move(cancelled).TakeError().WithContext(
                "while cancelling Vulkan generation retirement"));
        }
        return Result<void>::Err(std::move(error));
    };

    auto replacement = active.swapchain->CreateReplacement(width, height);
    const VulkanSwapchainReplacementDisposition disposition = replacement.GetDisposition();
    if (disposition == VulkanSwapchainReplacementDisposition::DeferredZeroExtent) {
        auto cancelled = presentationRetirementTracker_->CancelReservation(retirementId);
        if (cancelled.IsErr()) {
            return cancelled;
        }
        record.extentChanged = true;
        record.pendingWidth = 0;
        record.pendingHeight = 0;
        record.acquireWasSuboptimal = false;
        return Result<void>::Ok();
    }
    if (disposition == VulkanSwapchainReplacementDisposition::FailedBeforeOldRetirement) {
        return cancelReservation(std::move(replacement).TakeError());
    }

    std::optional<Error> replacementFailure;
    if (disposition == VulkanSwapchainReplacementDisposition::Created) {
        nextGeneration->swapchain.emplace(std::move(replacement).TakeReplacement());
        if (nextGeneration->swapchain->GetFrameSyncSlotCount() != maxFramesInFlight_) {
            replacementFailure =
                Error(ErrorCode::InvalidState,
                      "Vulkan target recreation changed the frozen device frame-slot count",
                      ErrorSubsystem::Rendering);
            nextGeneration.reset();
        } else {
            auto fences = CreatePresentFences(*nextGeneration);
            if (fences.IsErr()) {
                replacementFailure = std::move(fences).TakeError();
                nextGeneration.reset();
            }
        }
    } else {
        replacementFailure = std::move(replacement).TakeError();
    }

    auto committed = presentationRetirementTracker_->CommitReservation(retirementId);
    if (committed.IsErr()) {
        return Result<void>::Err(std::move(committed).TakeError().WithContext(
            "after vkCreateSwapchainKHR retired the previous generation"));
    }
    retiredGenerationRecords_.push_back(VulkanRetiredGenerationRecord{
        .retirementId = retirementId,
        .owner = owner,
        .generation = std::move(record.activeGeneration),
        .wsiMode = wsiMode,
        .wsiCompletionIdentity = wsiCompletionIdentity,
    });
    ++record.retiredGenerationCount;
    record.activeGeneration = std::move(nextGeneration);
    record.acquireWasSuboptimal = false;

    if (replacementFailure.has_value()) {
        return Result<void>::Err(std::move(*replacementFailure));
    }
    record.extentChanged = false;
    record.pendingWidth = 0;
    record.pendingHeight = 0;
    return Result<void>::Ok();
}

auto VulkanDevice::Impl::PresentActiveTargets(GpuProgressValue submittedProgress)
    -> Result<std::vector<PresentationTargetSubmitOutcome>> {
    if (!submittedProgress.IsValid() || activePresentationTargets_.empty()) {
        return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
            ErrorCode::InvalidState,
            "PresentActiveTargets requires submitted progress and acquired targets",
            ErrorSubsystem::Rendering);
    }

    std::vector<VkSemaphore> waitSemaphores;
    std::vector<VkSwapchainKHR> swapchains;
    std::vector<std::uint32_t> imageIndices;
    std::vector<VkResult> targetResults(activePresentationTargets_.size(), VK_SUCCESS);
#if defined(VK_EXT_swapchain_maintenance1)
    std::vector<VkFence> presentFences;
#endif
    waitSemaphores.reserve(activePresentationTargets_.size());
    swapchains.reserve(activePresentationTargets_.size());
    imageIndices.reserve(activePresentationTargets_.size());

    for (PresentationTargetHandle handle : activePresentationTargets_) {
        auto recordResult = ResolveActivePresentationRecord(handle, "PresentActiveTargets");
        if (recordResult.IsErr()) {
            return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
                std::move(recordResult).TakeError());
        }
        auto& record = recordResult.Unwrap().get();
        auto& generation = *record.activeGeneration;
        const std::uint32_t imageIndex = generation.swapchain->GetCurrentImageIndex();
        const VkSemaphore renderFinished =
            generation.swapchain->GetCurrentRenderFinishedSemaphore();
        if (renderFinished == VK_NULL_HANDLE) {
            return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
                ErrorCode::InvalidState,
                "Vulkan presentation target has no render-finished semaphore",
                ErrorSubsystem::Rendering);
        }
        waitSemaphores.push_back(renderFinished);
        swapchains.push_back(generation.swapchain->Get());
        imageIndices.push_back(imageIndex);
#if defined(VK_EXT_swapchain_maintenance1)
        if (presentFenceEnabled_) {
            const auto selected = activePresentFenceIndices_.find(handle);
            if (selected == activePresentFenceIndices_.end() ||
                selected->second >= generation.presentFences.size() ||
                selected->second >= generation.presentFencePending.size()) {
                return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
                    ErrorCode::InvalidState,
                    "Vulkan active presentation target has no pre-submission fence reservation",
                    ErrorSubsystem::Rendering);
            }
            const std::uint32_t fenceIndex = selected->second;
            if (generation.presentFencePending[fenceIndex] ||
                generation.presentFences[fenceIndex] == VK_NULL_HANDLE) {
                return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
                    ErrorCode::InvalidState,
                    "Vulkan active presentation fence reservation is not submit-ready",
                    ErrorSubsystem::Rendering);
            }
            presentFences.push_back(generation.presentFences[fenceIndex]);
        }
#endif
    }

#if defined(VK_EXT_swapchain_maintenance1)
    VkSwapchainPresentFenceInfoEXT fenceInfo{};
    if (presentFenceEnabled_) {
        fenceInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_EXT;
        fenceInfo.swapchainCount = static_cast<std::uint32_t>(presentFences.size());
        fenceInfo.pFences = presentFences.data();
    }
#endif
    VkPresentInfoKHR presentInfo{};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
#if defined(VK_EXT_swapchain_maintenance1)
    presentInfo.pNext = presentFenceEnabled_ ? &fenceInfo : nullptr;
#endif
    presentInfo.waitSemaphoreCount = static_cast<std::uint32_t>(waitSemaphores.size());
    presentInfo.pWaitSemaphores = waitSemaphores.data();
    presentInfo.swapchainCount = static_cast<std::uint32_t>(swapchains.size());
    presentInfo.pSwapchains = swapchains.data();
    presentInfo.pImageIndices = imageIndices.data();
    presentInfo.pResults = targetResults.data();
    const VkResult overallResult = vkQueuePresentKHR(presentQueue_, &presentInfo);
    if (overallResult == VK_ERROR_DEVICE_LOST) {
        RecordDeviceLost("vkQueuePresentKHR reported VK_ERROR_DEVICE_LOST");
        return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
            MakeVkError("vkQueuePresentKHR", overallResult));
    }
    const bool queuedPresentOperations = detail::VulkanPresentCallQueuedOperations(overallResult);

    std::vector<PresentationTargetSubmitOutcome> outcomes;
    outcomes.reserve(activePresentationTargets_.size());
    for (std::size_t index = 0; index < activePresentationTargets_.size(); ++index) {
        const PresentationTargetHandle handle = activePresentationTargets_[index];
        auto& record = presentationTargets_[handle.index];
        auto& generation = *record.activeGeneration;
        const VkResult effectiveResult =
            detail::ResolveVulkanTargetPresentResult(overallResult, targetResults[index]);
        const auto status = detail::ClassifyVulkanPresentResult(effectiveResult);
        if (status.RequestsRecreation()) {
            generation.swapchain->RequestRecreation();
        }
        generation.lastGpuProgress = submittedProgress;
        if (queuedPresentOperations) {
            generation.hasQueuedPresent = true;
            generation.presentCompletionObserved = false;
            generation.lastPresentSerial = nextPresentSerial_++;
#if defined(VK_EXT_swapchain_maintenance1)
            if (presentFenceEnabled_) {
                const auto selected = activePresentFenceIndices_.find(handle);
                if (selected == activePresentFenceIndices_.end() ||
                    selected->second >= generation.presentFencePending.size()) {
                    return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
                        ErrorCode::InvalidState,
                        "Vulkan queued presentation lost its reserved fence identity",
                        ErrorSubsystem::Rendering);
                }
                generation.presentFencePending[selected->second] = true;
            }
#endif
        }
        switch (status.disposition) {
        case detail::VulkanPresentDisposition::Presented:
        case detail::VulkanPresentDisposition::PresentedSuboptimal: {
            const VkExtent2D extent = generation.swapchain->GetExtent();
            outcomes.emplace_back(PresentedTarget{
                .target = handle,
                .width = extent.width,
                .height = extent.height,
                .suboptimal =
                    record.acquireWasSuboptimal ||
                    status.disposition == detail::VulkanPresentDisposition::PresentedSuboptimal,
            });
            record.acquireWasSuboptimal = false;
            break;
        }
        case detail::VulkanPresentDisposition::OutOfDate:
            outcomes.emplace_back(NotPresentedTarget{
                .target = handle,
                .reason = NotPresentedReason::OutOfDate,
            });
            break;
        case detail::VulkanPresentDisposition::SurfaceLost:
            outcomes.emplace_back(NotPresentedTarget{
                .target = handle,
                .reason = NotPresentedReason::SurfaceLost,
            });
            break;
        case detail::VulkanPresentDisposition::DeviceLost:
            RecordDeviceLost("Vulkan target present reported device lost");
            return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
                MakeVkError("vkQueuePresentKHR(target)", effectiveResult));
        case detail::VulkanPresentDisposition::Failed:
            outcomes.emplace_back(FailedPresentationTarget{
                .target = handle,
                .failure = MakeVkError("vkQueuePresentKHR(target)", effectiveResult),
            });
            break;
        }
    }
    return Result<std::vector<PresentationTargetSubmitOutcome>>::Ok(std::move(outcomes));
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

auto VulkanDevice::CreatePresentationTarget(const platform::Window& window,
                                            const PresentationTargetDesc& desc)
    -> Result<PresentationTargetHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<PresentationTargetHandle>::Err(ErrorCode::NotInitialized,
                                                     "Vulkan device is not initialized",
                                                     ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<PresentationTargetHandle>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("CreatePresentationTarget"),
            ErrorSubsystem::Rendering);
    }
    if (impl_->frameExecutor_.IsFrameInProgress() || impl_->activePresentationBatchSerial_ != 0) {
        return Result<PresentationTargetHandle>::Err(
            ErrorCode::InvalidState,
            "CreatePresentationTarget requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }
    return impl_->CreatePresentationTargetRecord(window, desc, false);
}

auto VulkanDevice::GetPresentationTargetInfo(PresentationTargetHandle target) const
    -> Result<PresentationTargetInfo> {
    if (!impl_) {
        return Result<PresentationTargetInfo>::Err(ErrorCode::NotInitialized,
                                                   "Vulkan device is not initialized",
                                                   ErrorSubsystem::Rendering);
    }
    auto identity = impl_->presentationTargetRegistry_.ResolveLive(ToBackendTarget(target),
                                                                   "GetPresentationTargetInfo");
    if (identity.IsErr()) {
        return Result<PresentationTargetInfo>::Err(std::move(identity).TakeError());
    }
    auto record = impl_->ResolvePresentationRecord(target, "GetPresentationTargetInfo");
    if (record.IsErr()) {
        return Result<PresentationTargetInfo>::Err(std::move(record).TakeError());
    }
    const auto& native = record.Unwrap().get();
    const auto& swapchain = *native.activeGeneration->swapchain;
    const VkExtent2D extent = swapchain.GetExtent();
    return Result<PresentationTargetInfo>::Ok(PresentationTargetInfo{
        .windowId = identity.Unwrap().get().windowId,
        .colorFormat = FromVkSwapchainFormat(swapchain.GetFormat()),
        .width = extent.width,
        .height = extent.height,
        .actualPresentMode = FromVkPresentMode(swapchain.GetPresentMode()),
        .pacingRole = ToPublicPacingRole(identity.Unwrap().get().pacingRole),
    });
}

auto VulkanDevice::NotifyPresentationTargetExtentChanged(PresentationTargetHandle target,
                                                         std::uint32_t width, std::uint32_t height)
    -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Vulkan device is not initialized",
                                 ErrorSubsystem::Rendering);
    }
    if (impl_->frameExecutor_.IsFrameInProgress() || impl_->activePresentationBatchSerial_ != 0) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "NotifyPresentationTargetExtentChanged requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }
    auto record = impl_->ResolvePresentationRecord(target, "NotifyPresentationTargetExtentChanged");
    if (record.IsErr()) {
        return Result<void>::Err(std::move(record).TakeError());
    }
    record.Unwrap().get().pendingWidth = width;
    record.Unwrap().get().pendingHeight = height;
    record.Unwrap().get().extentChanged = true;
    return Result<void>::Ok();
}

auto VulkanDevice::BeginPresentationBatch(std::span<const PresentationTargetRequest> requests)
    -> Result<BeginPresentationBatchOutcome> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<BeginPresentationBatchOutcome>::Err(ErrorCode::NotInitialized,
                                                          "Vulkan device is not initialized",
                                                          ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("BeginPresentationBatch"),
            ErrorSubsystem::Rendering);
    }
    if (requests.empty()) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::InvalidData, "BeginPresentationBatch requires at least one target",
            ErrorSubsystem::Rendering);
    }
    if (impl_->frameExecutor_.IsFrameInProgress() || impl_->activePresentationBatchSerial_ != 0) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::InvalidState, "A Vulkan presentation batch is already active",
            ErrorSubsystem::Rendering);
    }
    if (impl_->nextPresentationBatchSerial_ == 0 || impl_->nextPresentSerial_ == 0 ||
        requests.size() >
            std::numeric_limits<std::uint64_t>::max() - impl_->nextPresentSerial_ + 1U) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::PoolExhausted, "Vulkan presentation identity serial space is exhausted",
            ErrorSubsystem::Rendering);
    }

    std::unordered_set<PresentationTargetHandle, PresentationTargetHandleHasher> uniqueTargets;
    uniqueTargets.reserve(requests.size());
    bool includesPrimary = false;
    for (const PresentationTargetRequest& request : requests) {
        if (!uniqueTargets.insert(request.target).second) {
            return Result<BeginPresentationBatchOutcome>::Err(
                ErrorCode::InvalidData, "BeginPresentationBatch contains a duplicate target",
                ErrorSubsystem::Rendering);
        }
        auto record = impl_->ResolvePresentationRecord(request.target, "BeginPresentationBatch");
        if (record.IsErr()) {
            return Result<BeginPresentationBatchOutcome>::Err(std::move(record).TakeError());
        }
        includesPrimary = includesPrimary || request.target == impl_->primaryPresentationTarget_;
    }
    if (!includesPrimary) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::InvalidData,
            "BeginPresentationBatch normal-running requests must include the primary target",
            ErrorSubsystem::Rendering);
    }

    for (const PresentationTargetRequest& request : requests) {
        auto& record = impl_->ResolvePresentationRecord(request.target, "BeginPresentationBatch")
                           .Unwrap()
                           .get();
        if (record.extentChanged && (record.pendingWidth == 0 || record.pendingHeight == 0)) {
            continue;
        }
        auto recreate =
            impl_->RecreatePresentationTarget(request.target, record, "BeginPresentationBatch");
        if (recreate.IsErr()) {
            return Result<BeginPresentationBatchOutcome>::Err(std::move(recreate).TakeError());
        }
    }
    auto prepared = impl_->frameExecutor_.PrepareFrameSlot();
    if (prepared.IsErr()) {
        return Result<BeginPresentationBatchOutcome>::Err(std::move(prepared).TakeError());
    }

    std::vector<AcquiredPresentationTarget> acquired;
    std::vector<UnavailablePresentationTarget> unavailable;
    std::vector<FailedPresentationTargetAcquire> failed;
    std::vector<PresentationTargetHandle> acquiredHandles;
    acquired.reserve(requests.size());
    unavailable.reserve(requests.size());
    failed.reserve(requests.size());
    acquiredHandles.reserve(requests.size());
    const std::uint32_t frameSlot = impl_->frameExecutor_.GetCurrentFrameSlot();

    std::unordered_map<PresentationTargetHandle, std::uint32_t, PresentationTargetHandleHasher>
        preselectedPresentFences;
    std::unordered_map<PresentationTargetHandle, std::uint32_t, PresentationTargetHandleHasher>
        acquiredPresentFences;
    std::unordered_set<PresentationTargetHandle, PresentationTargetHandleHasher>
        presentFenceBackPressure;
    if (impl_->presentFenceEnabled_) {
        preselectedPresentFences.reserve(requests.size());
        acquiredPresentFences.reserve(requests.size());
        presentFenceBackPressure.reserve(requests.size());
        for (const PresentationTargetRequest& request : requests) {
            auto& record =
                impl_->ResolvePresentationRecord(request.target, "BeginPresentationBatch fence")
                    .Unwrap()
                    .get();
            if (record.extentChanged && (record.pendingWidth == 0 || record.pendingHeight == 0)) {
                continue;
            }
            auto selected = impl_->SelectPresentFence(*record.activeGeneration);
            if (selected.IsErr()) {
                impl_->frameExecutor_.CancelFrameSlotPreparation();
                return Result<BeginPresentationBatchOutcome>::Err(std::move(selected).TakeError());
            }
            const std::optional<std::uint32_t> selectedIndex = selected.Unwrap();
            if (!selectedIndex.has_value()) {
                presentFenceBackPressure.insert(request.target);
                continue;
            }
            preselectedPresentFences.emplace(request.target, *selectedIndex);
        }
    }

    for (const PresentationTargetRequest& request : requests) {
        auto& record = impl_->ResolvePresentationRecord(request.target, "BeginPresentationBatch")
                           .Unwrap()
                           .get();
        if (record.extentChanged && (record.pendingWidth == 0 || record.pendingHeight == 0)) {
            unavailable.push_back(UnavailablePresentationTarget{
                .target = request.target,
                .reason = PresentationUnavailableReason::ZeroExtent,
            });
            continue;
        }
        if (presentFenceBackPressure.contains(request.target)) {
            unavailable.push_back(UnavailablePresentationTarget{
                .target = request.target,
                .reason = PresentationUnavailableReason::NotReady,
            });
            continue;
        }
        auto identity = impl_->presentationTargetRegistry_.ResolveLive(
            ToBackendTarget(request.target), "BeginPresentationBatch pacing role");
        if (identity.IsErr()) {
            impl_->frameExecutor_.CancelFrameSlotPreparation();
            return Result<BeginPresentationBatchOutcome>::Err(std::move(identity).TakeError());
        }
        const auto pacingRole = ToPublicPacingRole(identity.Unwrap().get().pacingRole);
        const std::uint64_t timeout =
            pacingRole == PresentationPacingRole::PrimaryFramePacer ? UINT64_MAX : 0;
        const VkSemaphore acquireSemaphore =
            record.activeGeneration->swapchain->GetImageAvailableSemaphore(frameSlot);
        if (acquireSemaphore == VK_NULL_HANDLE) {
            impl_->frameExecutor_.CancelFrameSlotPreparation();
            return Result<BeginPresentationBatchOutcome>::Err(
                ErrorCode::InvalidState,
                "Vulkan target has no acquire semaphore for the device frame slot",
                ErrorSubsystem::Rendering);
        }
        const VkResult nativeResult = record.activeGeneration->swapchain->AcquireNextImage(
            acquireSemaphore, VK_NULL_HANDLE, timeout);
        const auto status = detail::ClassifyVulkanAcquireResult(nativeResult);
        switch (status.disposition) {
        case detail::VulkanAcquireDisposition::Acquired:
        case detail::VulkanAcquireDisposition::AcquiredSuboptimal: {
            record.acquireWasSuboptimal =
                status.disposition == detail::VulkanAcquireDisposition::AcquiredSuboptimal;
            auto info = GetPresentationTargetInfo(request.target);
            if (info.IsErr()) {
                impl_->frameExecutor_.CancelFrameSlotPreparation();
                impl_->RecordDeviceLost(
                    "Vulkan acquired an image but could not resolve target information");
                return Result<BeginPresentationBatchOutcome>::Err(std::move(info).TakeError());
            }
            acquired.push_back(AcquiredPresentationTarget{
                .target = request.target,
                .info = info.Unwrap(),
            });
            acquiredHandles.push_back(request.target);
            if (impl_->presentFenceEnabled_) {
                const auto selected = preselectedPresentFences.find(request.target);
                if (selected == preselectedPresentFences.end()) {
                    impl_->frameExecutor_.CancelFrameSlotPreparation();
                    impl_->RecordDeviceLost(
                        "Vulkan acquired an image without a presentation fence reservation");
                    return Result<BeginPresentationBatchOutcome>::Err(
                        ErrorCode::InvalidState,
                        "Vulkan acquired target lost its presentation fence reservation",
                        ErrorSubsystem::Rendering);
                }
                acquiredPresentFences.emplace(request.target, selected->second);
            }
            break;
        }
        case detail::VulkanAcquireDisposition::NotReady:
        case detail::VulkanAcquireDisposition::TimedOut:
            unavailable.push_back(UnavailablePresentationTarget{
                .target = request.target,
                .reason = PresentationUnavailableReason::NotReady,
            });
            break;
        case detail::VulkanAcquireDisposition::OutOfDate:
            unavailable.push_back(UnavailablePresentationTarget{
                .target = request.target,
                .reason = PresentationUnavailableReason::OutOfDate,
            });
            break;
        case detail::VulkanAcquireDisposition::SurfaceLost:
            unavailable.push_back(UnavailablePresentationTarget{
                .target = request.target,
                .reason = PresentationUnavailableReason::SurfaceLost,
            });
            break;
        case detail::VulkanAcquireDisposition::DeviceLost:
            impl_->frameExecutor_.CancelFrameSlotPreparation();
            impl_->RecordDeviceLost("vkAcquireNextImageKHR reported VK_ERROR_DEVICE_LOST");
            return Result<BeginPresentationBatchOutcome>::Err(
                MakeVkError("vkAcquireNextImageKHR", nativeResult));
        case detail::VulkanAcquireDisposition::Failed:
            failed.push_back(FailedPresentationTargetAcquire{
                .target = request.target,
                .failure = MakeVkError("vkAcquireNextImageKHR", nativeResult),
            });
            break;
        }
    }

    if (acquired.empty()) {
        impl_->frameExecutor_.CancelFrameSlotPreparation();
        return Result<BeginPresentationBatchOutcome>::Ok(PresentationBatchInactive{
            .unavailable = std::move(unavailable),
            .failed = std::move(failed),
        });
    }
    auto frame = impl_->frameExecutor_.ActivatePreparedFrame();
    if (frame.IsErr()) {
        impl_->RecordDeviceLost(
            "Vulkan acquired presentation images but failed to activate the device frame");
        return Result<BeginPresentationBatchOutcome>::Err(std::move(frame).TakeError());
    }
    const std::uint64_t batchSerial = impl_->nextPresentationBatchSerial_++;
    impl_->activePresentationBatchSerial_ = batchSerial;
    impl_->activePresentationTargets_ = std::move(acquiredHandles);
    impl_->activePresentFenceIndices_ = std::move(acquiredPresentFences);
    return Result<BeginPresentationBatchOutcome>::Ok(PresentationBatchActive{
        .batch = CreatePresentationBatchToken(batchSerial),
        .frame = frame.Unwrap(),
        .acquired = std::move(acquired),
        .unavailable = std::move(unavailable),
        .failed = std::move(failed),
    });
}

auto VulkanDevice::AbortPresentationBatch(PresentationBatch&& batch) -> Result<void> {
    if (!impl_ || impl_->activePresentationBatchSerial_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "AbortPresentationBatch requires an active batch",
                                 ErrorSubsystem::Rendering);
    }
    auto consumed =
        ConsumePresentationBatchToken(std::move(batch), impl_->activePresentationBatchSerial_);
    if (consumed.IsErr()) {
        return consumed;
    }

    std::vector<VulkanAbortPresentationImage> images;
    std::vector<VkSemaphore> waitSemaphores;
    std::vector<VkSemaphore> signalSemaphores;
    images.reserve(impl_->activePresentationTargets_.size());
    waitSemaphores.reserve(impl_->activePresentationTargets_.size());
    signalSemaphores.reserve(impl_->activePresentationTargets_.size());
    const std::uint32_t frameSlot = impl_->frameExecutor_.GetCurrentFrameSlot();
    for (PresentationTargetHandle handle : impl_->activePresentationTargets_) {
        auto recordResult =
            impl_->ResolveActivePresentationRecord(handle, "AbortPresentationBatch");
        if (recordResult.IsErr()) {
            impl_->ClearActivePresentationBatch();
            return Result<void>::Err(std::move(recordResult).TakeError());
        }
        auto& record = recordResult.Unwrap().get();
        images.push_back(VulkanAbortPresentationImage{
            .image = record.activeGeneration->swapchain->GetCurrentImage(),
            .currentLayout = record.activeGeneration->swapchain->GetCurrentImageLayout(),
        });
        waitSemaphores.push_back(
            record.activeGeneration->swapchain->GetImageAvailableSemaphore(frameSlot));
        signalSemaphores.push_back(
            record.activeGeneration->swapchain->GetCurrentRenderFinishedSemaphore());
    }
    auto submitted = impl_->frameExecutor_.AbortFrame(images, waitSemaphores, signalSemaphores);
    if (submitted.IsErr()) {
        impl_->ClearActivePresentationBatch();
        return Result<void>::Err(std::move(submitted).TakeError());
    }
    for (PresentationTargetHandle handle : impl_->activePresentationTargets_) {
        impl_->presentationTargets_[handle.index]
            .activeGeneration->swapchain->SetCurrentImageLayout(VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    }
    auto presented = impl_->PresentActiveTargets(submitted.Unwrap());
    impl_->ClearActivePresentationBatch();
    if (presented.IsErr()) {
        return Result<void>::Err(std::move(presented).TakeError());
    }
    for (auto& outcome : presented.Unwrap()) {
        if (auto* failure = std::get_if<FailedPresentationTarget>(&outcome)) {
            return Result<void>::Err(std::move(failure->failure));
        }
    }
    return Result<void>::Ok();
}

auto VulkanDevice::SubmitAndPresent(PresentationBatch&& batch, RHICommandList& cmdList)
    -> Result<SubmitPresentationBatchOutcome> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<SubmitPresentationBatchOutcome>::Err(
            ErrorCode::NotInitialized, "Vulkan SubmitAndPresent requires an initialized device",
            ErrorSubsystem::Rendering);
    }
    if (!impl_->frameExecutor_.IsFrameInProgress() || impl_->activePresentationBatchSerial_ == 0) {
        return Result<SubmitPresentationBatchOutcome>::Err(
            ErrorCode::InvalidState, "Vulkan SubmitAndPresent requires an active batch",
            ErrorSubsystem::Rendering);
    }
    auto consumed =
        ConsumePresentationBatchToken(std::move(batch), impl_->activePresentationBatchSerial_);
    if (consumed.IsErr()) {
        return Result<SubmitPresentationBatchOutcome>::Err(std::move(consumed).TakeError());
    }

    auto abortActiveFrame = [this]() -> Result<void> {
        std::vector<VulkanAbortPresentationImage> images;
        std::vector<VkSemaphore> waits;
        std::vector<VkSemaphore> signals;
        const std::uint32_t frameSlot = impl_->frameExecutor_.GetCurrentFrameSlot();
        for (PresentationTargetHandle handle : impl_->activePresentationTargets_) {
            auto recordResult =
                impl_->ResolveActivePresentationRecord(handle, "SubmitAndPresent abort cleanup");
            if (recordResult.IsErr()) {
                return Result<void>::Err(std::move(recordResult).TakeError());
            }
            auto& record = recordResult.Unwrap().get();
            images.push_back(VulkanAbortPresentationImage{
                .image = record.activeGeneration->swapchain->GetCurrentImage(),
                .currentLayout = record.activeGeneration->swapchain->GetCurrentImageLayout(),
            });
            waits.push_back(
                record.activeGeneration->swapchain->GetImageAvailableSemaphore(frameSlot));
            signals.push_back(
                record.activeGeneration->swapchain->GetCurrentRenderFinishedSemaphore());
        }
        auto submitted = impl_->frameExecutor_.AbortFrame(images, waits, signals);
        if (submitted.IsErr()) {
            return Result<void>::Err(std::move(submitted).TakeError());
        }
        for (PresentationTargetHandle handle : impl_->activePresentationTargets_) {
            impl_->presentationTargets_[handle.index]
                .activeGeneration->swapchain->SetCurrentImageLayout(
                    VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        }
        auto presented = impl_->PresentActiveTargets(submitted.Unwrap());
        if (presented.IsErr()) {
            return Result<void>::Err(std::move(presented).TakeError());
        }
        return Result<void>::Ok();
    };
    auto failBeforeSubmission =
        [this, &abortActiveFrame](Error failure) -> Result<SubmitPresentationBatchOutcome> {
        auto cleanup = abortActiveFrame();
        impl_->ClearActivePresentationBatch();
        if (cleanup.IsErr()) {
            failure = std::move(failure).WithRelated(
                std::move(cleanup).TakeError().WithContext("cleaning up acquired Vulkan images"));
        }
        return Result<SubmitPresentationBatchOutcome>::Err(std::move(failure));
    };

    if (IsDeviceLost()) {
        return failBeforeSubmission(Error(ErrorCode::DeviceLost,
                                          impl_->DeviceLostMessage("SubmitAndPresent"),
                                          ErrorSubsystem::Rendering));
    }
    if (!impl_->frameExecutor_.IsCurrentCommandList(cmdList)) {
        return failBeforeSubmission(
            Error(ErrorCode::InvalidState,
                  "SubmitAndPresent: command list not from the active Vulkan frame",
                  ErrorSubsystem::Rendering));
    }
    auto& vulkanCommandList = static_cast<VulkanCommandList&>(cmdList);
    if (!vulkanCommandList.IsExecutable()) {
        return failBeforeSubmission(Error(ErrorCode::InvalidState,
                                          "SubmitAndPresent: command list is not executable",
                                          ErrorSubsystem::Rendering));
    }

    const auto pendingPresentationLayouts = vulkanCommandList.GetPendingPresentationLayouts();
    for (PresentationTargetHandle handle : impl_->activePresentationTargets_) {
        VkImageLayout finalLayout = impl_->presentationTargets_[handle.index]
                                        .activeGeneration->swapchain->GetCurrentImageLayout();
        for (auto it = pendingPresentationLayouts.rbegin(); it != pendingPresentationLayouts.rend();
             ++it) {
            if (it->first == handle) {
                finalLayout = it->second;
                break;
            }
        }
        if (finalLayout != VK_IMAGE_LAYOUT_PRESENT_SRC_KHR) {
            return failBeforeSubmission(
                Error(ErrorCode::InvalidState,
                      "SubmitAndPresent: every acquired target must finish in Present state",
                      ErrorSubsystem::Rendering));
        }
    }

    std::vector<VkSemaphore> waitSemaphores;
    std::vector<VkSemaphore> signalSemaphores;
    waitSemaphores.reserve(impl_->activePresentationTargets_.size());
    signalSemaphores.reserve(impl_->activePresentationTargets_.size());
    const std::uint32_t frameSlot = impl_->frameExecutor_.GetCurrentFrameSlot();
    for (PresentationTargetHandle handle : impl_->activePresentationTargets_) {
        auto& record = impl_->presentationTargets_[handle.index];
        waitSemaphores.push_back(
            record.activeGeneration->swapchain->GetImageAvailableSemaphore(frameSlot));
        signalSemaphores.push_back(
            record.activeGeneration->swapchain->GetCurrentRenderFinishedSemaphore());
    }

    const std::vector<PresentationTargetHandle> acquiredTargets = impl_->activePresentationTargets_;
    auto submitted = impl_->frameExecutor_.Submit(cmdList, waitSemaphores, signalSemaphores);
    if (submitted.IsErr()) {
        Error failure = std::move(submitted).TakeError();
        impl_->RecordDeviceLost(
            "Vulkan queue submission failed after presentation images were acquired");
        impl_->ClearActivePresentationBatch();
        return Result<SubmitPresentationBatchOutcome>::Err(std::move(failure));
    }
    const GpuProgressValue submittedProgress = submitted.Unwrap();
    auto finishUntrackable = [this](std::string message,
                                    Error cause) -> Result<SubmitPresentationBatchOutcome> {
        impl_->RecordDeviceLost(message);
        impl_->ClearActivePresentationBatch();
        return Result<SubmitPresentationBatchOutcome>::Ok(RhiUntrackableSubmission(
            Error(ErrorCode::DeviceLost, std::move(message), ErrorSubsystem::Rendering)
                .WithRelated(std::move(cause))));
    };
    for (const auto& pending : pendingPresentationLayouts) {
        auto record = impl_->ResolveActivePresentationRecord(
            pending.first, "SubmitAndPresent presentation layout commit");
        if (record.IsErr()) {
            return finishUntrackable("Vulkan submitted work lost presentation layout ownership",
                                     std::move(record).TakeError());
        }
        record.Unwrap().get().activeGeneration->swapchain->SetCurrentImageLayout(pending.second);
    }

    auto targetOutcomes = impl_->PresentActiveTargets(submittedProgress);
    if (targetOutcomes.IsErr()) {
        return finishUntrackable("Vulkan GPU submission became untrackable during presentation",
                                 std::move(targetOutcomes).TakeError());
    }
    impl_->ClearActivePresentationBatch();
    auto validated = SubmittedPresentationBatch::Create(submittedProgress, acquiredTargets,
                                                        std::move(targetOutcomes).Unwrap());
    if (validated.IsErr()) {
        return finishUntrackable("Vulkan submitted batch produced an invalid target outcome set",
                                 std::move(validated).TakeError());
    }
    return Result<SubmitPresentationBatchOutcome>::Ok(std::move(validated).Unwrap());
}

auto VulkanDevice::ReleasePresentationTarget(PresentationTargetHandle target)
    -> Result<PresentationTargetRetirementTicket> {
    if (!impl_ || !impl_->presentationRetirementTracker_.has_value()) {
        return Result<PresentationTargetRetirementTicket>::Err(ErrorCode::NotInitialized,
                                                               "Vulkan device is not initialized",
                                                               ErrorSubsystem::Rendering);
    }
    if (impl_->frameExecutor_.IsFrameInProgress() || impl_->activePresentationBatchSerial_ != 0) {
        return Result<PresentationTargetRetirementTicket>::Err(
            ErrorCode::InvalidState,
            "ReleasePresentationTarget requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }
    if (impl_->presentationRetirementTracker_->OutstandingRetirementCount() >=
        kMaxOutstandingPresentationRetirements) {
        return Result<PresentationTargetRetirementTicket>::Err(
            ErrorCode::PoolExhausted, "Vulkan presentation retirement queue budget is exhausted",
            ErrorSubsystem::Rendering);
    }

    auto record = impl_->ResolvePresentationOwnerRecord(target, "ReleasePresentationTarget");
    if (record.IsErr()) {
        return Result<PresentationTargetRetirementTicket>::Err(std::move(record).TakeError());
    }
    const auto& native = record.Unwrap().get();
    auto wsiMode = ::duct::rhi::detail::BackendPresentationWsiRetirementMode::AlreadyComplete;
    std::uint64_t wsiCompletionIdentity = 0;
    GpuProgressValue lastGpuProgress{};
    if (native.activeGeneration != nullptr) {
        const auto& active = *native.activeGeneration;
        lastGpuProgress = active.lastGpuProgress;
        if (!active.hasQueuedPresent) {
            // The active generation has no WSI work beyond its GPU frontier.
        } else if (impl_->presentFenceEnabled_) {
            if (active.presentFences.empty() ||
                active.presentFences.size() != active.presentFencePending.size()) {
                return Result<PresentationTargetRetirementTicket>::Err(
                    ErrorCode::InvalidState,
                    "Vulkan presentation retirement fence pool storage is inconsistent",
                    ErrorSubsystem::Rendering);
            }
            if (std::any_of(active.presentFencePending.begin(), active.presentFencePending.end(),
                            [](std::uint8_t pending) { return pending != 0; })) {
                if (active.lastPresentSerial == 0) {
                    return Result<PresentationTargetRetirementTicket>::Err(
                        ErrorCode::InvalidState,
                        "Vulkan pollable presentation retirement has no completion identity",
                        ErrorSubsystem::Rendering);
                }
                wsiMode =
                    ::duct::rhi::detail::BackendPresentationWsiRetirementMode::PollableCompletion;
                wsiCompletionIdentity = active.lastPresentSerial;
            }
        } else {
            wsiMode =
                ::duct::rhi::detail::BackendPresentationWsiRetirementMode::SharedPresentQueueDrain;
        }
    }

    auto reservation = impl_->presentationRetirementTracker_->Reserve(
        ::duct::rhi::detail::BackendPresentationResourceRetirementRequest{
            .lastGpuProgress = lastGpuProgress,
            .wsiMode = wsiMode,
            .wsiCompletionIdentity = wsiCompletionIdentity,
        });
    if (reservation.IsErr()) {
        return Result<PresentationTargetRetirementTicket>::Err(std::move(reservation).TakeError());
    }
    const auto retirementId = reservation.Unwrap();
    auto retirement = impl_->presentationTargetRegistry_.BeginRetirement(ToBackendTarget(target));
    if (retirement.IsErr()) {
        Error error = std::move(retirement).TakeError();
        auto cancel = impl_->presentationRetirementTracker_->CancelReservation(retirementId);
        if (cancel.IsErr()) {
            error = std::move(error).WithRelated(
                std::move(cancel).TakeError().WithContext("while cancelling Vulkan retirement"));
        }
        return Result<PresentationTargetRetirementTicket>::Err(std::move(error));
    }
    const auto key = retirement.Unwrap();
    auto commit = impl_->presentationRetirementTracker_->CommitReservation(retirementId);
    if (commit.IsErr()) {
        return Result<PresentationTargetRetirementTicket>::Err(
            std::move(commit).TakeError().WithContext(
                "after Vulkan presentation registry entered Retiring"));
    }
    impl_->presentationRetirementRecords_.push_back(VulkanPresentationRetirementRecord{
        .key = key,
        .retirementId = retirementId,
        .wsiMode = wsiMode,
        .wsiCompletionIdentity = wsiCompletionIdentity,
    });
    return Result<PresentationTargetRetirementTicket>::Ok(
        PresentationTargetRetirementTicket{.serial = key.serial});
}

auto VulkanDevice::ServicePresentationTargetRetirements(PresentationRetirementServiceMode mode)
    -> Result<PresentationRetirementServiceResult> {
    if (!impl_ || !impl_->presentationRetirementTracker_.has_value()) {
        return Result<PresentationRetirementServiceResult>::Err(ErrorCode::NotInitialized,
                                                                "Vulkan device is not initialized",
                                                                ErrorSubsystem::Rendering);
    }
    if (impl_->frameExecutor_.IsFrameInProgress() || impl_->activePresentationBatchSerial_ != 0) {
        return Result<PresentationRetirementServiceResult>::Err(
            ErrorCode::InvalidState,
            "ServicePresentationTargetRetirements requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }

    auto completedGpuProgressResult = impl_->frameExecutor_.PollCompletedGpuProgress();
    if (completedGpuProgressResult.IsErr()) {
        return Result<PresentationRetirementServiceResult>::Err(
            std::move(completedGpuProgressResult).TakeError());
    }
    GpuProgressValue completedGpuProgress = completedGpuProgressResult.Unwrap();

    struct CompletedPresentFencePool {
        VulkanPresentationGeneration* generation = nullptr;
        std::vector<std::uint32_t> fenceIndices;
    };
    std::vector<::duct::rhi::detail::BackendPollablePresentCompletionEvidence>
        completedPresentations;
    std::vector<CompletedPresentFencePool> completedPresentFencePools;
    const std::size_t pollableCapacity =
        impl_->presentationRetirementRecords_.size() + impl_->retiredGenerationRecords_.size();
    completedPresentations.reserve(pollableCapacity);
    completedPresentFencePools.reserve(pollableCapacity);

    auto pollGeneration = [&](::duct::rhi::detail::BackendPresentationRetirementId retirementId,
                              std::uint64_t completionIdentity,
                              VulkanPresentationGeneration& generation) -> Result<void> {
        if (generation.presentFences.empty() ||
            generation.presentFences.size() != generation.presentFencePending.size()) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Vulkan pollable retirement fence pool storage is inconsistent",
                ErrorSubsystem::Rendering);
        }
        if (generation.presentCompletionObserved) {
            if (std::any_of(generation.presentFencePending.begin(),
                            generation.presentFencePending.end(),
                            [](std::uint8_t pending) { return pending != 0; })) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Vulkan presentation completion was observed with pending fences",
                    ErrorSubsystem::Rendering);
            }
            return Result<void>::Ok();
        }

        std::vector<std::uint32_t> pendingFenceIndices;
        pendingFenceIndices.reserve(generation.presentFences.size());
        bool allPresentationsComplete = true;
        for (std::size_t index = 0; index < generation.presentFences.size(); ++index) {
            if (!generation.presentFencePending[index]) {
                continue;
            }
            const VkFence fence = generation.presentFences[index];
            if (fence == VK_NULL_HANDLE) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Vulkan pollable retirement fence pool contains a null pending fence",
                    ErrorSubsystem::Rendering);
            }
            pendingFenceIndices.push_back(static_cast<std::uint32_t>(index));
            const VkResult fenceStatus = vkGetFenceStatus(impl_->device_, fence);
            if (fenceStatus == VK_NOT_READY) {
                allPresentationsComplete = false;
                continue;
            }
            if (fenceStatus != VK_SUCCESS) {
                impl_->RecordVkFailure("Vulkan presentation retirement fence poll", fenceStatus);
                return Result<void>::Err(
                    MakeVkError("Vulkan presentation retirement fence poll", fenceStatus));
            }
        }
        if (pendingFenceIndices.empty()) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Vulkan pollable retirement lost all pending presentation fences",
                ErrorSubsystem::Rendering);
        }
        if (!allPresentationsComplete) {
            return Result<void>::Ok();
        }
        completedPresentations.push_back(
            ::duct::rhi::detail::BackendPollablePresentCompletionEvidence{
                .id = retirementId,
                .completionIdentity = completionIdentity,
            });
        completedPresentFencePools.push_back(CompletedPresentFencePool{
            .generation = &generation,
            .fenceIndices = std::move(pendingFenceIndices),
        });
        return Result<void>::Ok();
    };

    for (const auto& ticket : impl_->presentationRetirementRecords_) {
        if (ticket.retired ||
            ticket.wsiMode !=
                ::duct::rhi::detail::BackendPresentationWsiRetirementMode::PollableCompletion) {
            continue;
        }
        auto registryRecord = impl_->presentationTargetRegistry_.ResolveRetiring(
            ticket.key, "ServicePresentationTargetRetirements");
        if (registryRecord.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(
                std::move(registryRecord).TakeError());
        }
        if (ticket.key.index >= impl_->presentationTargets_.size()) {
            return Result<PresentationRetirementServiceResult>::Err(
                ErrorCode::InvalidState,
                "Vulkan retirement references a target slot outside native storage",
                ErrorSubsystem::Rendering);
        }
        auto& native = impl_->presentationTargets_[ticket.key.index];
        if (native.activeGeneration == nullptr) {
            return Result<PresentationRetirementServiceResult>::Err(
                ErrorCode::InvalidState,
                "Vulkan pollable target retirement has no active generation",
                ErrorSubsystem::Rendering);
        }
        auto polled = pollGeneration(ticket.retirementId, ticket.wsiCompletionIdentity,
                                     *native.activeGeneration);
        if (polled.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(std::move(polled).TakeError());
        }
    }
    for (auto& retired : impl_->retiredGenerationRecords_) {
        if (retired.wsiMode !=
            ::duct::rhi::detail::BackendPresentationWsiRetirementMode::PollableCompletion) {
            continue;
        }
        if (retired.generation == nullptr) {
            return Result<PresentationRetirementServiceResult>::Err(
                ErrorCode::InvalidState,
                "Vulkan retired-generation record has no native generation",
                ErrorSubsystem::Rendering);
        }
        auto polled = pollGeneration(retired.retirementId, retired.wsiCompletionIdentity,
                                     *retired.generation);
        if (polled.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(std::move(polled).TakeError());
        }
    }

    auto service = impl_->presentationRetirementTracker_->Service(
        ::duct::rhi::detail::BackendPresentationRetirementServiceMode::PollOnly,
        ::duct::rhi::detail::BackendPresentationRetirementServiceEvidence{
            .completedGpuProgress = completedGpuProgress,
            .completedPollablePresentations = completedPresentations,
        });
    if (service.IsErr()) {
        return Result<PresentationRetirementServiceResult>::Err(std::move(service).TakeError());
    }
    for (const CompletedPresentFencePool& completed : completedPresentFencePools) {
        DUCT_ASSERT(completed.generation != nullptr,
                    "Completed Vulkan presentation fence pool must retain its generation");
        for (std::uint32_t fenceIndex : completed.fenceIndices) {
            completed.generation->presentFencePending[fenceIndex] = false;
        }
        completed.generation->presentCompletionObserved = true;
    }

    auto backendResult = std::move(service).Unwrap();
    if (backendResult.presentQueueDrainRequired &&
        mode == PresentationRetirementServiceMode::AllowPresentQueueDrain) {
        const VkResult waitResult = vkQueueWaitIdle(impl_->presentQueue_);
        if (waitResult != VK_SUCCESS) {
            impl_->RecordVkFailure("vkQueueWaitIdle(presentation retirement)", waitResult);
            return Result<PresentationRetirementServiceResult>::Err(
                MakeVkError("vkQueueWaitIdle(presentation retirement)", waitResult));
        }
        auto refreshedGpuProgress = impl_->frameExecutor_.PollCompletedGpuProgress();
        if (refreshedGpuProgress.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(
                std::move(refreshedGpuProgress).TakeError());
        }
        auto drained = impl_->presentationRetirementTracker_->Service(
            ::duct::rhi::detail::BackendPresentationRetirementServiceMode::AllowPresentQueueDrain,
            ::duct::rhi::detail::BackendPresentationRetirementServiceEvidence{
                .completedGpuProgress = refreshedGpuProgress.Unwrap(),
                .sharedPresentQueueDrainCompleted = true,
            });
        if (drained.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(std::move(drained).TakeError());
        }
        backendResult = std::move(drained).Unwrap();
    }

    std::uint32_t retiredCount = 0;
    for (const auto retirementId : backendResult.readyForDestruction) {
        const auto retiredGeneration = std::find_if(
            impl_->retiredGenerationRecords_.begin(), impl_->retiredGenerationRecords_.end(),
            [retirementId](const VulkanRetiredGenerationRecord& record) {
                return record.retirementId == retirementId;
            });
        if (retiredGeneration != impl_->retiredGenerationRecords_.end()) {
            if (retiredGeneration->owner.index >= impl_->presentationTargets_.size() ||
                retiredGeneration->generation == nullptr) {
                return Result<PresentationRetirementServiceResult>::Err(
                    ErrorCode::InvalidState,
                    "Vulkan retired generation has no matching target owner or native payload",
                    ErrorSubsystem::Rendering);
            }
            auto& owner = impl_->presentationTargets_[retiredGeneration->owner.index];
            if (owner.retiredGenerationCount == 0) {
                return Result<PresentationRetirementServiceResult>::Err(
                    ErrorCode::InvalidState, "Vulkan retired-generation owner count underflow",
                    ErrorSubsystem::Rendering);
            }
            impl_->DestroyPresentFences(*retiredGeneration->generation);
            retiredGeneration->generation.reset();
            --owner.retiredGenerationCount;
            auto acknowledged =
                impl_->presentationRetirementTracker_->AcknowledgeDestruction(retirementId);
            if (acknowledged.IsErr()) {
                return Result<PresentationRetirementServiceResult>::Err(
                    std::move(acknowledged).TakeError());
            }
            impl_->retiredGenerationRecords_.erase(retiredGeneration);
            continue;
        }

        const auto ticket = std::find_if(
            impl_->presentationRetirementRecords_.begin(),
            impl_->presentationRetirementRecords_.end(), [retirementId](const auto& entry) {
                return !entry.retired && entry.retirementId == retirementId;
            });
        if (ticket == impl_->presentationRetirementRecords_.end()) {
            return Result<PresentationRetirementServiceResult>::Err(
                ErrorCode::InvalidState,
                "Vulkan retirement readiness has no matching native payload",
                ErrorSubsystem::Rendering);
        }
        const auto key = ticket->key;
        auto retiring = impl_->presentationTargetRegistry_.ResolveRetiring(
            key, "ServicePresentationTargetRetirements destruction");
        if (retiring.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(
                std::move(retiring).TakeError());
        }
        if (key.index >= impl_->presentationTargets_.size()) {
            return Result<PresentationRetirementServiceResult>::Err(
                ErrorCode::InvalidState,
                "Vulkan retirement references a target slot outside native storage",
                ErrorSubsystem::Rendering);
        }
        auto& native = impl_->presentationTargets_[key.index];
        if (native.retiredGenerationCount != 0) {
            continue;
        }
        if (native.activeGeneration != nullptr) {
            impl_->DestroyPresentFences(*native.activeGeneration);
            native.activeGeneration.reset();
        }
        if (native.surface != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(impl_->instance_.Get(), native.surface, nullptr);
            native.surface = VK_NULL_HANDLE;
        }
        native = VulkanPresentationRecord{};
        if (impl_->primaryPresentationTarget_.index == key.index &&
            impl_->primaryPresentationTarget_.generation == key.generation) {
            impl_->primaryPresentationTarget_ = {};
        }

        auto registryCompletion = impl_->presentationTargetRegistry_.CompleteRetirement(key);
        if (registryCompletion.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(
                std::move(registryCompletion).TakeError());
        }
        auto acknowledged =
            impl_->presentationRetirementTracker_->AcknowledgeDestruction(retirementId);
        if (acknowledged.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(
                std::move(acknowledged).TakeError());
        }
        ticket->retired = true;
        ++retiredCount;
    }
    return Result<PresentationRetirementServiceResult>::Ok(PresentationRetirementServiceResult{
        .retiredTicketCount = retiredCount,
        .presentQueueDrainRequired = backendResult.presentQueueDrainRequired,
    });
}

auto VulkanDevice::IsPresentationTargetRetired(PresentationTargetRetirementTicket ticket) const
    -> Result<bool> {
    if (!impl_ || !ticket.IsValid()) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "IsPresentationTargetRetired requires a valid ticket",
                                 ErrorSubsystem::Rendering);
    }
    const auto found = std::find_if(impl_->presentationRetirementRecords_.begin(),
                                    impl_->presentationRetirementRecords_.end(),
                                    [ticket](const VulkanPresentationRetirementRecord& entry) {
                                        return entry.key.serial == ticket.serial;
                                    });
    if (found == impl_->presentationRetirementRecords_.end()) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "IsPresentationTargetRetired received a stale ticket",
                                 ErrorSubsystem::Rendering);
    }
    return Result<bool>::Ok(found->retired);
}

// ── WaitIdle ────────────────────────────────────────────────────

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

auto VulkanDevice::ResolveActivePresentationImage(PresentationTargetHandle target) const
    -> Result<VulkanPresentationImageBinding> {
    if (!impl_) {
        return Result<VulkanPresentationImageBinding>::Err(ErrorCode::NotInitialized,
                                                           "Vulkan device is not initialized",
                                                           ErrorSubsystem::Rendering);
    }
    if (!impl_->IsAcquiredInActiveBatch(target)) {
        return Result<VulkanPresentationImageBinding>::Err(
            ErrorCode::InvalidState,
            "Presentation attachment target was not acquired by the active batch",
            ErrorSubsystem::Rendering);
    }
    auto record = impl_->ResolvePresentationRecord(target, "ResolveActivePresentationImage");
    if (record.IsErr()) {
        return Result<VulkanPresentationImageBinding>::Err(std::move(record).TakeError());
    }
    const auto& native = record.Unwrap().get();
    const auto& swapchain = *native.activeGeneration->swapchain;
    return Result<VulkanPresentationImageBinding>::Ok(VulkanPresentationImageBinding{
        .image = swapchain.GetCurrentImage(),
        .imageView = swapchain.GetCurrentImageView(),
        .layout = swapchain.GetCurrentImageLayout(),
        .extent = swapchain.GetExtent(),
        .format = swapchain.GetFormat(),
        .colorFormat = FromVkSwapchainFormat(swapchain.GetFormat()),
        .transferSource = native.transferSource,
    });
}

auto VulkanDevice::CommitActivePresentationImageLayout(PresentationTargetHandle target,
                                                       VkImageLayout layout) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Vulkan device is not initialized",
                                 ErrorSubsystem::Rendering);
    }
    auto record =
        impl_->ResolveActivePresentationRecord(target, "CommitActivePresentationImageLayout");
    if (record.IsErr()) {
        return Result<void>::Err(std::move(record).TakeError());
    }
    record.Unwrap().get().activeGeneration->swapchain->SetCurrentImageLayout(layout);
    return Result<void>::Ok();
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
