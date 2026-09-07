#include "vk_presentation_owner.h"

#include "vk_common.h"
#include "vk_swapchain.h"
#include "vk_swapchain_status.h"

#include "engine/core/error/assert.h"
#include "engine/core/log/log.h"
#include "engine/platform/vulkan_surface.h"

#include <algorithm>
#include <limits>
#include <new>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace duct::rhi::vulkan {

namespace {

inline constexpr std::uint32_t kMaxOutstandingPresentationRetirements = 64;
inline constexpr std::uint32_t kMaxPresentFencesPerTarget = 64;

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

struct PresentationTargetHandleHasher {
    [[nodiscard]] auto operator()(PresentationTargetHandle handle) const noexcept -> std::size_t {
        return Hash(handle);
    }
};

} // namespace

struct VulkanPresentationOwner::Generation {
    std::optional<VulkanSwapchain> swapchain;
    std::vector<VkFence> presentFences;
    std::vector<std::uint8_t> presentFencePending;
    GpuProgressValue lastGpuProgress{};
    std::uint64_t lastPresentSerial = 0;
    bool hasQueuedPresent = false;
    bool presentCompletionObserved = false;
};

struct VulkanPresentationOwner::Record {
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    std::unique_ptr<Generation> activeGeneration;
    std::uint32_t pendingWidth = 0;
    std::uint32_t pendingHeight = 0;
    std::uint32_t retiredGenerationCount = 0;
    bool extentChanged = false;
    bool acquireWasSuboptimal = false;
    bool transferSource = false;
};

struct VulkanPresentationOwner::RetirementRecord {
    ::duct::rhi::detail::BackendPresentationTargetRetirementKey key{};
    ::duct::rhi::detail::BackendPresentationRetirementId retirementId{};
    ::duct::rhi::detail::BackendPresentationWsiRetirementMode wsiMode =
        ::duct::rhi::detail::BackendPresentationWsiRetirementMode::AlreadyComplete;
    std::uint64_t wsiCompletionIdentity = 0;
    bool retired = false;
};

struct VulkanPresentationOwner::RetiredGenerationRecord {
    ::duct::rhi::detail::BackendPresentationRetirementId retirementId{};
    PresentationTargetHandle owner{};
    std::unique_ptr<Generation> generation;
    ::duct::rhi::detail::BackendPresentationWsiRetirementMode wsiMode =
        ::duct::rhi::detail::BackendPresentationWsiRetirementMode::AlreadyComplete;
    std::uint64_t wsiCompletionIdentity = 0;
};

struct VulkanPresentationOwner::Initialization {
    VulkanPresentationOwnerCreateInfo info;
    ::duct::rhi::detail::BackendPresentationResourceRetirementTracker retirementTracker;
};

auto VulkanPresentationRetirementPoll::PresentQueueDrainRequired() const noexcept -> bool {
    return result_.presentQueueDrainRequired;
}

VulkanPresentationOwner::VulkanPresentationOwner(Initialization initialization)
    : instance_(initialization.info.instance), physicalDevice_(initialization.info.physicalDevice),
      device_(initialization.info.device), presentQueue_(initialization.info.presentQueue),
      graphicsQueueFamily_(initialization.info.graphicsQueueFamily),
      presentQueueFamily_(initialization.info.presentQueueFamily),
      maxFramesInFlight_(initialization.info.maxFramesInFlight),
      presentFenceEnabled_(initialization.info.presentFenceEnabled),
      callbacks_(std::move(initialization.info.callbacks)),
      retirementTracker_(std::move(initialization.retirementTracker)) {}

VulkanPresentationOwner::~VulkanPresentationOwner() {
    DestroyNativeResources();
}

auto VulkanPresentationOwner::Create(VulkanPresentationOwnerCreateInfo info)
    -> Result<std::unique_ptr<VulkanPresentationOwner>> {
    if (info.instance == VK_NULL_HANDLE || info.physicalDevice == VK_NULL_HANDLE ||
        info.device == VK_NULL_HANDLE || info.presentQueue == VK_NULL_HANDLE ||
        info.maxFramesInFlight == 0 || !info.callbacks.recordDeviceLost ||
        !info.callbacks.recordVkFailure) {
        return Result<std::unique_ptr<VulkanPresentationOwner>>::Err(
            ErrorCode::InvalidData,
            "Vulkan presentation owner requires live native dependencies and failure callbacks",
            ErrorSubsystem::Rendering);
    }
    auto retirementTracker =
        ::duct::rhi::detail::BackendPresentationResourceRetirementTracker::Create(
            kMaxOutstandingPresentationRetirements);
    if (retirementTracker.IsErr()) {
        return Result<std::unique_ptr<VulkanPresentationOwner>>::Err(
            std::move(retirementTracker).TakeError());
    }

    std::unique_ptr<VulkanPresentationOwner> owner;
    try {
        owner.reset(new VulkanPresentationOwner(Initialization{
            .info = std::move(info),
            .retirementTracker = std::move(retirementTracker).Unwrap(),
        }));
        owner->retirementRecords_.reserve(kMaxOutstandingPresentationRetirements);
        owner->retiredGenerationRecords_.reserve(kMaxOutstandingPresentationRetirements);
    } catch (const std::bad_alloc&) {
        return Result<std::unique_ptr<VulkanPresentationOwner>>::Err(
            ErrorCode::PoolExhausted, "Vulkan presentation owner storage allocation failed",
            ErrorSubsystem::Rendering);
    }
    return Result<std::unique_ptr<VulkanPresentationOwner>>::Ok(std::move(owner));
}

void VulkanPresentationOwner::DestroyNativeResources() noexcept {
    for (auto& record : targets_) {
        if (record.activeGeneration != nullptr) {
            DestroyPresentFences(*record.activeGeneration);
            record.activeGeneration.reset();
        }
        if (record.surface != VK_NULL_HANDLE && instance_ != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(instance_, record.surface, nullptr);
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
    targets_.clear();
}

auto VulkanPresentationOwner::CreatePrimaryTarget(const platform::Window& window,
                                                  const PresentationTargetDesc& desc,
                                                  VkSurfaceKHR existingSurface)
    -> Result<PresentationTargetHandle> {
    if (desc.pacingRole != PresentationPacingRole::PrimaryFramePacer ||
        existingSurface == VK_NULL_HANDLE) {
        return Result<PresentationTargetHandle>::Err(
            ErrorCode::InvalidData,
            "Vulkan primary target requires PrimaryFramePacer and the bootstrap surface",
            ErrorSubsystem::Rendering);
    }
    return CreateTargetRecord(window, desc, true, existingSurface);
}

auto VulkanPresentationOwner::CreateFollowerTarget(const platform::Window& window,
                                                   const PresentationTargetDesc& desc)
    -> Result<PresentationTargetHandle> {
    return CreateTargetRecord(window, desc, false, VK_NULL_HANDLE);
}

auto VulkanPresentationOwner::CreateTargetRecord(const platform::Window& window,
                                                 const PresentationTargetDesc& desc,
                                                 bool allowPrimary, VkSurfaceKHR existingSurface)
    -> Result<PresentationTargetHandle> {
    if (desc.pacingRole == PresentationPacingRole::PrimaryFramePacer && !allowPrimary) {
        return Result<PresentationTargetHandle>::Err(
            ErrorCode::InvalidData,
            "CreatePresentationTarget accepts only Follower; the primary is factory-owned",
            ErrorSubsystem::Rendering);
    }
    auto reserved = targetRegistry_.ReserveCreation(
        window.Id(), ToBackendPacingRole(desc.pacingRole), desc.debugName);
    if (reserved.IsErr()) {
        return Result<PresentationTargetHandle>::Err(std::move(reserved).TakeError());
    }
    const auto backendHandle = reserved.Unwrap();
    const PresentationTargetHandle publicHandle = ToPublicTarget(backendHandle);
    Record nativeRecord{};
    nativeRecord.surface = existingSurface;

    auto rollback = [&](Error root) -> Result<PresentationTargetHandle> {
        if (nativeRecord.activeGeneration != nullptr) {
            DestroyPresentFences(*nativeRecord.activeGeneration);
            nativeRecord.activeGeneration.reset();
        }
        if (nativeRecord.surface != VK_NULL_HANDLE && instance_ != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(instance_, nativeRecord.surface, nullptr);
            nativeRecord.surface = VK_NULL_HANDLE;
        }
        auto identityRollback = targetRegistry_.RollbackCreation(backendHandle);
        if (identityRollback.IsErr()) {
            root = std::move(root).WithRelated(std::move(identityRollback)
                                                   .TakeError()
                                                   .WithContext("rolling back target identity"));
        }
        return Result<PresentationTargetHandle>::Err(std::move(root));
    };

    if (nativeRecord.surface == VK_NULL_HANDLE) {
        auto surfaceResult = platform::CreateVulkanSurface(instance_, window);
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
    auto transparent = window.HasTransparentFramebuffer();
    if (transparent.IsErr()) {
        return rollback(std::move(transparent).TakeError());
    }
    auto swapchainResult = VulkanSwapchain::Create(
        physicalDevice_, device_, nativeRecord.surface, graphicsQueueFamily_, presentQueueFamily_,
        maxFramesInFlight_, desc.preferredPresentMode, width, height, desc.transferSource,
        maxFramesInFlight_, transparent.Unwrap());
    if (swapchainResult.IsErr()) {
        return rollback(std::move(swapchainResult).TakeError());
    }
    nativeRecord.activeGeneration = std::make_unique<Generation>();
    nativeRecord.activeGeneration->swapchain.emplace(std::move(swapchainResult).Unwrap());
    nativeRecord.transferSource = desc.transferSource;
    auto fences = CreatePresentFences(*nativeRecord.activeGeneration);
    if (fences.IsErr()) {
        return rollback(std::move(fences).TakeError());
    }

    if (targets_.size() <= publicHandle.index) {
        targets_.resize(static_cast<std::size_t>(publicHandle.index) + 1U);
    }
    targets_[publicHandle.index] = std::move(nativeRecord);
    auto committed = targetRegistry_.CommitCreation(backendHandle);
    if (committed.IsErr()) {
        auto& stored = targets_[publicHandle.index];
        if (stored.activeGeneration != nullptr) {
            DestroyPresentFences(*stored.activeGeneration);
            stored.activeGeneration.reset();
        }
        if (stored.surface != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(instance_, stored.surface, nullptr);
        }
        stored = {};
        auto rolledBack = targetRegistry_.RollbackCreation(backendHandle);
        Error failure = std::move(committed).TakeError();
        if (rolledBack.IsErr()) {
            failure = std::move(failure).WithRelated(std::move(rolledBack).TakeError());
        }
        return Result<PresentationTargetHandle>::Err(std::move(failure));
    }
    if (desc.pacingRole == PresentationPacingRole::PrimaryFramePacer) {
        primaryTarget_ = publicHandle;
    }
    return Result<PresentationTargetHandle>::Ok(publicHandle);
}

auto VulkanPresentationOwner::ResolveOwnerRecord(PresentationTargetHandle handle,
                                                 const char* operation)
    -> Result<std::reference_wrapper<Record>> {
    auto identity = targetRegistry_.ResolveLive(ToBackendTarget(handle), operation);
    if (identity.IsErr()) {
        return Result<std::reference_wrapper<Record>>::Err(std::move(identity).TakeError());
    }
    if (handle.index >= targets_.size() || targets_[handle.index].surface == VK_NULL_HANDLE) {
        return Result<std::reference_wrapper<Record>>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": presentation identity has no native Vulkan target",
            ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<Record>>::Ok(std::ref(targets_[handle.index]));
}

auto VulkanPresentationOwner::ResolveOwnerRecord(PresentationTargetHandle handle,
                                                 const char* operation) const
    -> Result<std::reference_wrapper<const Record>> {
    auto identity = targetRegistry_.ResolveLive(ToBackendTarget(handle), operation);
    if (identity.IsErr()) {
        return Result<std::reference_wrapper<const Record>>::Err(std::move(identity).TakeError());
    }
    if (handle.index >= targets_.size() || targets_[handle.index].surface == VK_NULL_HANDLE) {
        return Result<std::reference_wrapper<const Record>>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": presentation identity has no native Vulkan target",
            ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<const Record>>::Ok(std::cref(targets_[handle.index]));
}

auto VulkanPresentationOwner::ResolveRecord(PresentationTargetHandle handle, const char* operation)
    -> Result<std::reference_wrapper<Record>> {
    auto owner = ResolveOwnerRecord(handle, operation);
    if (owner.IsErr()) {
        return owner;
    }
    if (owner.Unwrap().get().activeGeneration == nullptr ||
        !owner.Unwrap().get().activeGeneration->swapchain.has_value()) {
        return Result<std::reference_wrapper<Record>>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": presentation target has no active Vulkan generation",
            ErrorSubsystem::Rendering);
    }
    return owner;
}

auto VulkanPresentationOwner::ResolveRecord(PresentationTargetHandle handle,
                                            const char* operation) const
    -> Result<std::reference_wrapper<const Record>> {
    auto owner = ResolveOwnerRecord(handle, operation);
    if (owner.IsErr()) {
        return owner;
    }
    if (owner.Unwrap().get().activeGeneration == nullptr ||
        !owner.Unwrap().get().activeGeneration->swapchain.has_value()) {
        return Result<std::reference_wrapper<const Record>>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": presentation target has no active Vulkan generation",
            ErrorSubsystem::Rendering);
    }
    return owner;
}

auto VulkanPresentationOwner::ResolveActiveRecord(PresentationTargetHandle handle,
                                                  const char* operation)
    -> Result<std::reference_wrapper<Record>> {
    if (!IsAcquiredInActiveBatch(handle)) {
        return Result<std::reference_wrapper<Record>>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": target was not acquired by the active batch",
            ErrorSubsystem::Rendering);
    }
    return ResolveRecord(handle, operation);
}

auto VulkanPresentationOwner::ResolveActiveRecord(PresentationTargetHandle handle,
                                                  const char* operation) const
    -> Result<std::reference_wrapper<const Record>> {
    if (!IsAcquiredInActiveBatch(handle)) {
        return Result<std::reference_wrapper<const Record>>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": target was not acquired by the active batch",
            ErrorSubsystem::Rendering);
    }
    return ResolveRecord(handle, operation);
}

auto VulkanPresentationOwner::GetTargetInfo(PresentationTargetHandle target) const
    -> Result<PresentationTargetInfo> {
    auto identity =
        targetRegistry_.ResolveLive(ToBackendTarget(target), "GetPresentationTargetInfo");
    if (identity.IsErr()) {
        return Result<PresentationTargetInfo>::Err(std::move(identity).TakeError());
    }
    auto record = ResolveRecord(target, "GetPresentationTargetInfo");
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

auto VulkanPresentationOwner::NotifyTargetExtentChanged(PresentationTargetHandle target,
                                                        std::uint32_t width, std::uint32_t height)
    -> Result<void> {
    auto record = ResolveRecord(target, "NotifyPresentationTargetExtentChanged");
    if (record.IsErr()) {
        return Result<void>::Err(std::move(record).TakeError());
    }
    record.Unwrap().get().pendingWidth = width;
    record.Unwrap().get().pendingHeight = height;
    record.Unwrap().get().extentChanged = true;
    return Result<void>::Ok();
}

auto VulkanPresentationOwner::CreatePresentFences(Generation& generation) -> Result<void> {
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
            callbacks_.recordVkFailure("vkCreateFence(presentation)", result);
            return Result<void>::Err(MakeVkError("vkCreateFence(presentation)", result));
        }
    }
    return Result<void>::Ok();
}

void VulkanPresentationOwner::DestroyPresentFences(Generation& generation) noexcept {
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

auto VulkanPresentationOwner::SelectPresentFence(Generation& generation)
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
            callbacks_.recordVkFailure("vkGetFenceStatus(presentation pool)", statuses[index]);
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
            callbacks_.recordVkFailure("vkCreateFence(presentation pool growth)", createResult);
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
        callbacks_.recordVkFailure("vkGetFenceStatus(presentation pool)", selection.nativeResult);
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
            callbacks_.recordVkFailure("vkResetFences(presentation pool)", reset);
            return Result<std::optional<std::uint32_t>>::Err(
                MakeVkError("vkResetFences(presentation pool)", reset));
        }
        generation.presentFencePending[selection.index] = false;
    }
    return Result<std::optional<std::uint32_t>>::Ok(selection.index);
}

auto VulkanPresentationOwner::RecreateTarget(PresentationTargetHandle owner, Record& record,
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

    std::unique_ptr<Generation> nextGeneration;
    try {
        nextGeneration = std::make_unique<Generation>();
        nextGeneration->presentFences.reserve(kMaxPresentFencesPerTarget);
        nextGeneration->presentFencePending.reserve(kMaxPresentFencesPerTarget);
    } catch (const std::bad_alloc&) {
        return Result<void>::Err(
            ErrorCode::PoolExhausted,
            "Vulkan replacement generation storage allocation failed before native creation",
            ErrorSubsystem::Rendering);
    }

    auto reservation = retirementTracker_.Reserve(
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
        auto cancelled = retirementTracker_.CancelReservation(retirementId);
        if (cancelled.IsErr()) {
            error = std::move(error).WithRelated(std::move(cancelled).TakeError().WithContext(
                "while cancelling Vulkan generation retirement"));
        }
        return Result<void>::Err(std::move(error));
    };

    auto replacement = active.swapchain->CreateReplacement(width, height);
    const VulkanSwapchainReplacementDisposition disposition = replacement.GetDisposition();
    if (disposition == VulkanSwapchainReplacementDisposition::DeferredZeroExtent) {
        auto cancelled = retirementTracker_.CancelReservation(retirementId);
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

    auto committed = retirementTracker_.CommitReservation(retirementId);
    if (committed.IsErr()) {
        return Result<void>::Err(std::move(committed).TakeError().WithContext(
            "after vkCreateSwapchainKHR retired the previous generation"));
    }
    retiredGenerationRecords_.push_back(RetiredGenerationRecord{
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

auto VulkanPresentationOwner::PreflightBatch(std::span<const PresentationTargetRequest> requests)
    -> Result<void> {
    if (requests.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginPresentationBatch requires at least one target",
                                 ErrorSubsystem::Rendering);
    }
    if (HasActiveBatch()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "A Vulkan presentation batch is already active",
                                 ErrorSubsystem::Rendering);
    }
    if (nextBatchSerial_ == 0 || nextPresentSerial_ == 0 ||
        requests.size() > std::numeric_limits<std::uint64_t>::max() - nextPresentSerial_ + 1U) {
        return Result<void>::Err(ErrorCode::PoolExhausted,
                                 "Vulkan presentation identity serial space is exhausted",
                                 ErrorSubsystem::Rendering);
    }

    std::unordered_set<PresentationTargetHandle, PresentationTargetHandleHasher> uniqueTargets;
    uniqueTargets.reserve(requests.size());
    bool includesPrimary = false;
    for (const PresentationTargetRequest& request : requests) {
        if (!uniqueTargets.insert(request.target).second) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "BeginPresentationBatch contains a duplicate target",
                                     ErrorSubsystem::Rendering);
        }
        auto record = ResolveRecord(request.target, "BeginPresentationBatch");
        if (record.IsErr()) {
            return Result<void>::Err(std::move(record).TakeError());
        }
        includesPrimary = includesPrimary || request.target == primaryTarget_;
    }
    if (!includesPrimary) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "BeginPresentationBatch normal-running requests must include the primary target",
            ErrorSubsystem::Rendering);
    }

    for (const PresentationTargetRequest& request : requests) {
        auto& record = ResolveRecord(request.target, "BeginPresentationBatch").Unwrap().get();
        if (record.extentChanged && (record.pendingWidth == 0 || record.pendingHeight == 0)) {
            continue;
        }
        auto recreate = RecreateTarget(request.target, record, "BeginPresentationBatch");
        if (recreate.IsErr()) {
            return recreate;
        }
    }
    return Result<void>::Ok();
}

auto VulkanPresentationOwner::AcquirePreparedBatch(
    std::span<const PresentationTargetRequest> requests, std::uint32_t frameSlot)
    -> Result<VulkanAcquiredPresentationBatch> {
    VulkanAcquiredPresentationBatch acquiredBatch;
    acquiredBatch.acquired.reserve(requests.size());
    acquiredBatch.unavailable.reserve(requests.size());
    acquiredBatch.failed.reserve(requests.size());
    acquiredBatch.acquiredTargets.reserve(requests.size());
    acquiredBatch.acquiredPresentFenceIndices.reserve(requests.size());

    std::unordered_map<PresentationTargetHandle, std::uint32_t, PresentationTargetHandleHasher>
        preselectedPresentFences;
    std::unordered_set<PresentationTargetHandle, PresentationTargetHandleHasher>
        presentFenceBackPressure;
    if (presentFenceEnabled_) {
        preselectedPresentFences.reserve(requests.size());
        presentFenceBackPressure.reserve(requests.size());
        for (const PresentationTargetRequest& request : requests) {
            auto recordResult = ResolveRecord(request.target, "BeginPresentationBatch fence");
            if (recordResult.IsErr()) {
                return Result<VulkanAcquiredPresentationBatch>::Err(
                    std::move(recordResult).TakeError());
            }
            auto& record = recordResult.Unwrap().get();
            if (record.extentChanged && (record.pendingWidth == 0 || record.pendingHeight == 0)) {
                continue;
            }
            auto selected = SelectPresentFence(*record.activeGeneration);
            if (selected.IsErr()) {
                return Result<VulkanAcquiredPresentationBatch>::Err(
                    std::move(selected).TakeError());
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
        auto recordResult = ResolveRecord(request.target, "BeginPresentationBatch");
        if (recordResult.IsErr()) {
            return Result<VulkanAcquiredPresentationBatch>::Err(
                std::move(recordResult).TakeError());
        }
        auto& record = recordResult.Unwrap().get();
        if (record.extentChanged && (record.pendingWidth == 0 || record.pendingHeight == 0)) {
            acquiredBatch.unavailable.push_back(UnavailablePresentationTarget{
                .target = request.target,
                .reason = PresentationUnavailableReason::ZeroExtent,
            });
            continue;
        }
        if (presentFenceBackPressure.contains(request.target)) {
            acquiredBatch.unavailable.push_back(UnavailablePresentationTarget{
                .target = request.target,
                .reason = PresentationUnavailableReason::NotReady,
            });
            continue;
        }
        auto identity = targetRegistry_.ResolveLive(ToBackendTarget(request.target),
                                                    "BeginPresentationBatch pacing role");
        if (identity.IsErr()) {
            return Result<VulkanAcquiredPresentationBatch>::Err(std::move(identity).TakeError());
        }
        const auto pacingRole = ToPublicPacingRole(identity.Unwrap().get().pacingRole);
        const std::uint64_t timeout =
            pacingRole == PresentationPacingRole::PrimaryFramePacer ? UINT64_MAX : 0;
        const VkSemaphore acquireSemaphore =
            record.activeGeneration->swapchain->GetImageAvailableSemaphore(frameSlot);
        if (acquireSemaphore == VK_NULL_HANDLE) {
            return Result<VulkanAcquiredPresentationBatch>::Err(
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
            auto info = GetTargetInfo(request.target);
            if (info.IsErr()) {
                callbacks_.recordDeviceLost(
                    "Vulkan acquired an image but could not resolve target information");
                return Result<VulkanAcquiredPresentationBatch>::Err(std::move(info).TakeError());
            }
            acquiredBatch.acquired.push_back(AcquiredPresentationTarget{
                .target = request.target,
                .info = info.Unwrap(),
            });
            acquiredBatch.acquiredTargets.push_back(request.target);
            if (presentFenceEnabled_) {
                const auto selected = preselectedPresentFences.find(request.target);
                if (selected == preselectedPresentFences.end()) {
                    callbacks_.recordDeviceLost(
                        "Vulkan acquired an image without a presentation fence reservation");
                    return Result<VulkanAcquiredPresentationBatch>::Err(
                        ErrorCode::InvalidState,
                        "Vulkan acquired target lost its presentation fence reservation",
                        ErrorSubsystem::Rendering);
                }
                acquiredBatch.acquiredPresentFenceIndices.emplace_back(request.target,
                                                                       selected->second);
            }
            break;
        }
        case detail::VulkanAcquireDisposition::NotReady:
        case detail::VulkanAcquireDisposition::TimedOut:
            acquiredBatch.unavailable.push_back(UnavailablePresentationTarget{
                .target = request.target,
                .reason = PresentationUnavailableReason::NotReady,
            });
            break;
        case detail::VulkanAcquireDisposition::OutOfDate:
            acquiredBatch.unavailable.push_back(UnavailablePresentationTarget{
                .target = request.target,
                .reason = PresentationUnavailableReason::OutOfDate,
            });
            break;
        case detail::VulkanAcquireDisposition::SurfaceLost:
            acquiredBatch.unavailable.push_back(UnavailablePresentationTarget{
                .target = request.target,
                .reason = PresentationUnavailableReason::SurfaceLost,
            });
            break;
        case detail::VulkanAcquireDisposition::DeviceLost:
            callbacks_.recordDeviceLost("vkAcquireNextImageKHR reported VK_ERROR_DEVICE_LOST");
            return Result<VulkanAcquiredPresentationBatch>::Err(
                MakeVkError("vkAcquireNextImageKHR", nativeResult));
        case detail::VulkanAcquireDisposition::Failed:
            acquiredBatch.failed.push_back(FailedPresentationTargetAcquire{
                .target = request.target,
                .failure = MakeVkError("vkAcquireNextImageKHR", nativeResult),
            });
            break;
        }
    }
    return Result<VulkanAcquiredPresentationBatch>::Ok(std::move(acquiredBatch));
}

auto VulkanPresentationOwner::ActivatePreparedBatch(
    std::vector<PresentationTargetHandle> acquiredTargets,
    std::vector<std::pair<PresentationTargetHandle, std::uint32_t>> acquiredPresentFenceIndices)
    -> Result<std::uint64_t> {
    if (HasActiveBatch() || acquiredTargets.empty()) {
        return Result<std::uint64_t>::Err(
            ErrorCode::InvalidState,
            "Vulkan presentation owner cannot activate an empty or overlapping batch",
            ErrorSubsystem::Rendering);
    }
    if (nextBatchSerial_ == 0) {
        return Result<std::uint64_t>::Err(ErrorCode::PoolExhausted,
                                          "Vulkan presentation batch serial space is exhausted",
                                          ErrorSubsystem::Rendering);
    }
    if (presentFenceEnabled_ && acquiredPresentFenceIndices.size() != acquiredTargets.size()) {
        return Result<std::uint64_t>::Err(
            ErrorCode::InvalidState,
            "Vulkan active batch requires one present-fence reservation per acquired target",
            ErrorSubsystem::Rendering);
    }
    const std::uint64_t serial = nextBatchSerial_++;
    activeTargets_ = std::move(acquiredTargets);
    activePresentFenceIndices_ = std::move(acquiredPresentFenceIndices);
    activeBatchSerial_ = serial;
    return Result<std::uint64_t>::Ok(serial);
}

auto VulkanPresentationOwner::ActiveBatchSerial() const noexcept -> std::uint64_t {
    return activeBatchSerial_;
}

auto VulkanPresentationOwner::HasActiveBatch() const noexcept -> bool {
    return activeBatchSerial_ != 0;
}

auto VulkanPresentationOwner::ActiveTargets() const noexcept
    -> std::span<const PresentationTargetHandle> {
    return activeTargets_;
}

void VulkanPresentationOwner::ClearActiveBatch() noexcept {
    activeTargets_.clear();
    activePresentFenceIndices_.clear();
    activeBatchSerial_ = 0;
}

auto VulkanPresentationOwner::IsAcquiredInActiveBatch(
    PresentationTargetHandle handle) const noexcept -> bool {
    return HasActiveBatch() &&
           std::find(activeTargets_.begin(), activeTargets_.end(), handle) != activeTargets_.end();
}

auto VulkanPresentationOwner::FindActivePresentFenceIndex(
    PresentationTargetHandle target) const noexcept -> const std::uint32_t* {
    const auto found =
        std::find_if(activePresentFenceIndices_.begin(), activePresentFenceIndices_.end(),
                     [target](const auto& entry) { return entry.first == target; });
    return found != activePresentFenceIndices_.end() ? &found->second : nullptr;
}

auto VulkanPresentationOwner::BuildAbortSynchronization(std::uint32_t frameSlot)
    -> Result<VulkanPresentationAbortSynchronization> {
    if (!HasActiveBatch()) {
        return Result<VulkanPresentationAbortSynchronization>::Err(
            ErrorCode::InvalidState, "Vulkan abort synchronization requires an active batch",
            ErrorSubsystem::Rendering);
    }
    VulkanPresentationAbortSynchronization synchronization;
    synchronization.images.reserve(activeTargets_.size());
    synchronization.waitSemaphores.reserve(activeTargets_.size());
    synchronization.signalSemaphores.reserve(activeTargets_.size());
    for (PresentationTargetHandle handle : activeTargets_) {
        auto recordResult = ResolveActiveRecord(handle, "AbortPresentationBatch");
        if (recordResult.IsErr()) {
            return Result<VulkanPresentationAbortSynchronization>::Err(
                std::move(recordResult).TakeError());
        }
        auto& swapchain = *recordResult.Unwrap().get().activeGeneration->swapchain;
        synchronization.images.push_back(VulkanAbortPresentationImage{
            .image = swapchain.GetCurrentImage(),
            .currentLayout = swapchain.GetCurrentImageLayout(),
        });
        synchronization.waitSemaphores.push_back(swapchain.GetImageAvailableSemaphore(frameSlot));
        synchronization.signalSemaphores.push_back(swapchain.GetCurrentRenderFinishedSemaphore());
    }
    return Result<VulkanPresentationAbortSynchronization>::Ok(std::move(synchronization));
}

auto VulkanPresentationOwner::ValidateActiveFinalLayouts(
    std::span<const std::pair<PresentationTargetHandle, VkImageLayout>> pendingLayouts) const
    -> Result<void> {
    for (PresentationTargetHandle handle : activeTargets_) {
        auto record = ResolveActiveRecord(handle, "SubmitAndPresent layout validation");
        if (record.IsErr()) {
            return Result<void>::Err(std::move(record).TakeError());
        }
        VkImageLayout finalLayout =
            record.Unwrap().get().activeGeneration->swapchain->GetCurrentImageLayout();
        for (auto it = pendingLayouts.rbegin(); it != pendingLayouts.rend(); ++it) {
            if (it->first == handle) {
                finalLayout = it->second;
                break;
            }
        }
        if (finalLayout != VK_IMAGE_LAYOUT_PRESENT_SRC_KHR) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "SubmitAndPresent: every acquired target must finish in Present state",
                ErrorSubsystem::Rendering);
        }
    }
    return Result<void>::Ok();
}

auto VulkanPresentationOwner::BuildSubmitSynchronization(std::uint32_t frameSlot) const
    -> Result<VulkanPresentationSubmitSynchronization> {
    if (!HasActiveBatch()) {
        return Result<VulkanPresentationSubmitSynchronization>::Err(
            ErrorCode::InvalidState, "Vulkan submit synchronization requires an active batch",
            ErrorSubsystem::Rendering);
    }
    VulkanPresentationSubmitSynchronization synchronization;
    synchronization.waitSemaphores.reserve(activeTargets_.size());
    synchronization.signalSemaphores.reserve(activeTargets_.size());
    synchronization.acquiredTargets = activeTargets_;
    for (PresentationTargetHandle handle : activeTargets_) {
        auto record = ResolveActiveRecord(handle, "SubmitAndPresent synchronization");
        if (record.IsErr()) {
            return Result<VulkanPresentationSubmitSynchronization>::Err(
                std::move(record).TakeError());
        }
        const auto& swapchain = *record.Unwrap().get().activeGeneration->swapchain;
        synchronization.waitSemaphores.push_back(swapchain.GetImageAvailableSemaphore(frameSlot));
        synchronization.signalSemaphores.push_back(swapchain.GetCurrentRenderFinishedSemaphore());
    }
    return Result<VulkanPresentationSubmitSynchronization>::Ok(std::move(synchronization));
}

auto VulkanPresentationOwner::CommitActiveLayouts(
    std::span<const std::pair<PresentationTargetHandle, VkImageLayout>> pendingLayouts)
    -> Result<void> {
    for (const auto& pending : pendingLayouts) {
        auto record =
            ResolveActiveRecord(pending.first, "SubmitAndPresent presentation layout commit");
        if (record.IsErr()) {
            return Result<void>::Err(std::move(record).TakeError());
        }
        record.Unwrap().get().activeGeneration->swapchain->SetCurrentImageLayout(pending.second);
    }
    return Result<void>::Ok();
}

auto VulkanPresentationOwner::SetAllActiveLayouts(VkImageLayout layout) -> Result<void> {
    for (PresentationTargetHandle handle : activeTargets_) {
        auto record = ResolveActiveRecord(handle, "Vulkan active presentation layout update");
        if (record.IsErr()) {
            return Result<void>::Err(std::move(record).TakeError());
        }
        record.Unwrap().get().activeGeneration->swapchain->SetCurrentImageLayout(layout);
    }
    return Result<void>::Ok();
}

auto VulkanPresentationOwner::PresentActiveTargets(GpuProgressValue submittedProgress)
    -> Result<std::vector<PresentationTargetSubmitOutcome>> {
    if (!submittedProgress.IsValid() || activeTargets_.empty()) {
        return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
            ErrorCode::InvalidState,
            "PresentActiveTargets requires submitted progress and acquired targets",
            ErrorSubsystem::Rendering);
    }

    std::vector<VkSemaphore> waitSemaphores;
    std::vector<VkSwapchainKHR> swapchains;
    std::vector<std::uint32_t> imageIndices;
    std::vector<VkResult> targetResults(activeTargets_.size(), VK_SUCCESS);
#if defined(VK_EXT_swapchain_maintenance1)
    std::vector<VkFence> presentFences;
#endif
    waitSemaphores.reserve(activeTargets_.size());
    swapchains.reserve(activeTargets_.size());
    imageIndices.reserve(activeTargets_.size());

    for (PresentationTargetHandle handle : activeTargets_) {
        auto recordResult = ResolveActiveRecord(handle, "PresentActiveTargets");
        if (recordResult.IsErr()) {
            return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
                std::move(recordResult).TakeError());
        }
        auto& generation = *recordResult.Unwrap().get().activeGeneration;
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
            const std::uint32_t* selected = FindActivePresentFenceIndex(handle);
            if (selected == nullptr || *selected >= generation.presentFences.size() ||
                *selected >= generation.presentFencePending.size()) {
                return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
                    ErrorCode::InvalidState,
                    "Vulkan active presentation target has no pre-submission fence reservation",
                    ErrorSubsystem::Rendering);
            }
            if (generation.presentFencePending[*selected] ||
                generation.presentFences[*selected] == VK_NULL_HANDLE) {
                return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
                    ErrorCode::InvalidState,
                    "Vulkan active presentation fence reservation is not submit-ready",
                    ErrorSubsystem::Rendering);
            }
            presentFences.push_back(generation.presentFences[*selected]);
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
        callbacks_.recordDeviceLost("vkQueuePresentKHR reported VK_ERROR_DEVICE_LOST");
        return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
            MakeVkError("vkQueuePresentKHR", overallResult));
    }
    const bool queuedPresentOperations = detail::VulkanPresentCallQueuedOperations(overallResult);

    std::vector<PresentationTargetSubmitOutcome> outcomes;
    outcomes.reserve(activeTargets_.size());
    for (std::size_t index = 0; index < activeTargets_.size(); ++index) {
        const PresentationTargetHandle handle = activeTargets_[index];
        auto& record = targets_[handle.index];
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
                const std::uint32_t* selected = FindActivePresentFenceIndex(handle);
                if (selected == nullptr || *selected >= generation.presentFencePending.size()) {
                    return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
                        ErrorCode::InvalidState,
                        "Vulkan queued presentation lost its reserved fence identity",
                        ErrorSubsystem::Rendering);
                }
                generation.presentFencePending[*selected] = true;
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
            callbacks_.recordDeviceLost("Vulkan target present reported device lost");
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

auto VulkanPresentationOwner::ResolveActiveImage(PresentationTargetHandle target) const
    -> Result<VulkanPresentationImageBinding> {
    auto record = ResolveActiveRecord(target, "ResolveActivePresentationImage");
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

auto VulkanPresentationOwner::CommitActiveImageLayout(PresentationTargetHandle target,
                                                      VkImageLayout layout) -> Result<void> {
    auto record = ResolveActiveRecord(target, "CommitActivePresentationImageLayout");
    if (record.IsErr()) {
        return Result<void>::Err(std::move(record).TakeError());
    }
    record.Unwrap().get().activeGeneration->swapchain->SetCurrentImageLayout(layout);
    return Result<void>::Ok();
}

auto VulkanPresentationOwner::ReleaseTarget(PresentationTargetHandle target)
    -> Result<PresentationTargetRetirementTicket> {
    if (retirementTracker_.OutstandingRetirementCount() >= kMaxOutstandingPresentationRetirements) {
        return Result<PresentationTargetRetirementTicket>::Err(
            ErrorCode::PoolExhausted, "Vulkan presentation retirement queue budget is exhausted",
            ErrorSubsystem::Rendering);
    }
    auto record = ResolveOwnerRecord(target, "ReleasePresentationTarget");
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
        } else if (presentFenceEnabled_) {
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

    auto reservation = retirementTracker_.Reserve(
        ::duct::rhi::detail::BackendPresentationResourceRetirementRequest{
            .lastGpuProgress = lastGpuProgress,
            .wsiMode = wsiMode,
            .wsiCompletionIdentity = wsiCompletionIdentity,
        });
    if (reservation.IsErr()) {
        return Result<PresentationTargetRetirementTicket>::Err(std::move(reservation).TakeError());
    }
    const auto retirementId = reservation.Unwrap();
    auto retirement = targetRegistry_.BeginRetirement(ToBackendTarget(target));
    if (retirement.IsErr()) {
        Error error = std::move(retirement).TakeError();
        auto cancel = retirementTracker_.CancelReservation(retirementId);
        if (cancel.IsErr()) {
            error = std::move(error).WithRelated(
                std::move(cancel).TakeError().WithContext("while cancelling Vulkan retirement"));
        }
        return Result<PresentationTargetRetirementTicket>::Err(std::move(error));
    }
    const auto key = retirement.Unwrap();
    auto commit = retirementTracker_.CommitReservation(retirementId);
    if (commit.IsErr()) {
        return Result<PresentationTargetRetirementTicket>::Err(
            std::move(commit).TakeError().WithContext(
                "after Vulkan presentation registry entered Retiring"));
    }
    retirementRecords_.push_back(RetirementRecord{
        .key = key,
        .retirementId = retirementId,
        .wsiMode = wsiMode,
        .wsiCompletionIdentity = wsiCompletionIdentity,
    });
    return Result<PresentationTargetRetirementTicket>::Ok(
        PresentationTargetRetirementTicket{.serial = key.serial});
}

auto VulkanPresentationOwner::PollRetirements(GpuProgressValue completedGpuProgress)
    -> Result<VulkanPresentationRetirementPoll> {
    struct CompletedPresentFencePool {
        Generation* generation = nullptr;
        std::vector<std::uint32_t> fenceIndices;
    };
    std::vector<::duct::rhi::detail::BackendPollablePresentCompletionEvidence>
        completedPresentations;
    std::vector<CompletedPresentFencePool> completedPresentFencePools;
    const std::size_t pollableCapacity =
        retirementRecords_.size() + retiredGenerationRecords_.size();
    completedPresentations.reserve(pollableCapacity);
    completedPresentFencePools.reserve(pollableCapacity);

    auto pollGeneration = [&](::duct::rhi::detail::BackendPresentationRetirementId retirementId,
                              std::uint64_t completionIdentity,
                              Generation& generation) -> Result<void> {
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
            const VkResult fenceStatus = vkGetFenceStatus(device_, fence);
            if (fenceStatus == VK_NOT_READY) {
                allPresentationsComplete = false;
                continue;
            }
            if (fenceStatus != VK_SUCCESS) {
                callbacks_.recordVkFailure("Vulkan presentation retirement fence poll",
                                           fenceStatus);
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

    for (const auto& ticket : retirementRecords_) {
        if (ticket.retired ||
            ticket.wsiMode !=
                ::duct::rhi::detail::BackendPresentationWsiRetirementMode::PollableCompletion) {
            continue;
        }
        auto registryRecord =
            targetRegistry_.ResolveRetiring(ticket.key, "ServicePresentationTargetRetirements");
        if (registryRecord.IsErr()) {
            return Result<VulkanPresentationRetirementPoll>::Err(
                std::move(registryRecord).TakeError());
        }
        if (ticket.key.index >= targets_.size()) {
            return Result<VulkanPresentationRetirementPoll>::Err(
                ErrorCode::InvalidState,
                "Vulkan retirement references a target slot outside native storage",
                ErrorSubsystem::Rendering);
        }
        auto& native = targets_[ticket.key.index];
        if (native.activeGeneration == nullptr) {
            return Result<VulkanPresentationRetirementPoll>::Err(
                ErrorCode::InvalidState,
                "Vulkan pollable target retirement has no active generation",
                ErrorSubsystem::Rendering);
        }
        auto polled = pollGeneration(ticket.retirementId, ticket.wsiCompletionIdentity,
                                     *native.activeGeneration);
        if (polled.IsErr()) {
            return Result<VulkanPresentationRetirementPoll>::Err(std::move(polled).TakeError());
        }
    }
    for (auto& retired : retiredGenerationRecords_) {
        if (retired.wsiMode !=
            ::duct::rhi::detail::BackendPresentationWsiRetirementMode::PollableCompletion) {
            continue;
        }
        if (retired.generation == nullptr) {
            return Result<VulkanPresentationRetirementPoll>::Err(
                ErrorCode::InvalidState,
                "Vulkan retired-generation record has no native generation",
                ErrorSubsystem::Rendering);
        }
        auto polled = pollGeneration(retired.retirementId, retired.wsiCompletionIdentity,
                                     *retired.generation);
        if (polled.IsErr()) {
            return Result<VulkanPresentationRetirementPoll>::Err(std::move(polled).TakeError());
        }
    }

    auto service = retirementTracker_.Service(
        ::duct::rhi::detail::BackendPresentationRetirementServiceMode::PollOnly,
        ::duct::rhi::detail::BackendPresentationRetirementServiceEvidence{
            .completedGpuProgress = completedGpuProgress,
            .completedPollablePresentations = completedPresentations,
        });
    if (service.IsErr()) {
        return Result<VulkanPresentationRetirementPoll>::Err(std::move(service).TakeError());
    }
    for (const CompletedPresentFencePool& completed : completedPresentFencePools) {
        DUCT_ASSERT(completed.generation != nullptr,
                    "Completed Vulkan presentation fence pool must retain its generation");
        for (std::uint32_t fenceIndex : completed.fenceIndices) {
            completed.generation->presentFencePending[fenceIndex] = false;
        }
        completed.generation->presentCompletionObserved = true;
    }
    return Result<VulkanPresentationRetirementPoll>::Ok(
        VulkanPresentationRetirementPoll(std::move(service).Unwrap()));
}

auto VulkanPresentationOwner::DrainPresentQueue() -> Result<void> {
    const VkResult waitResult = vkQueueWaitIdle(presentQueue_);
    if (waitResult != VK_SUCCESS) {
        callbacks_.recordVkFailure("vkQueueWaitIdle(presentation retirement)", waitResult);
        return Result<void>::Err(
            MakeVkError("vkQueueWaitIdle(presentation retirement)", waitResult));
    }
    return Result<void>::Ok();
}

auto VulkanPresentationOwner::CompleteSharedPresentQueueDrain(GpuProgressValue completedGpuProgress)
    -> Result<VulkanPresentationRetirementPoll> {
    auto drained = retirementTracker_.Service(
        ::duct::rhi::detail::BackendPresentationRetirementServiceMode::AllowPresentQueueDrain,
        ::duct::rhi::detail::BackendPresentationRetirementServiceEvidence{
            .completedGpuProgress = completedGpuProgress,
            .sharedPresentQueueDrainCompleted = true,
        });
    if (drained.IsErr()) {
        return Result<VulkanPresentationRetirementPoll>::Err(std::move(drained).TakeError());
    }
    return Result<VulkanPresentationRetirementPoll>::Ok(
        VulkanPresentationRetirementPoll(std::move(drained).Unwrap()));
}

auto VulkanPresentationOwner::FinalizeRetirements(VulkanPresentationRetirementPoll&& poll)
    -> Result<PresentationRetirementServiceResult> {
    auto backendResult = std::move(poll.result_);
    std::uint32_t retiredCount = 0;
    for (const auto retirementId : backendResult.readyForDestruction) {
        const auto retiredGeneration =
            std::find_if(retiredGenerationRecords_.begin(), retiredGenerationRecords_.end(),
                         [retirementId](const RetiredGenerationRecord& record) {
                             return record.retirementId == retirementId;
                         });
        if (retiredGeneration != retiredGenerationRecords_.end()) {
            if (retiredGeneration->owner.index >= targets_.size() ||
                retiredGeneration->generation == nullptr) {
                return Result<PresentationRetirementServiceResult>::Err(
                    ErrorCode::InvalidState,
                    "Vulkan retired generation has no matching target owner or native payload",
                    ErrorSubsystem::Rendering);
            }
            auto& owner = targets_[retiredGeneration->owner.index];
            if (owner.retiredGenerationCount == 0) {
                return Result<PresentationRetirementServiceResult>::Err(
                    ErrorCode::InvalidState, "Vulkan retired-generation owner count underflow",
                    ErrorSubsystem::Rendering);
            }
            DestroyPresentFences(*retiredGeneration->generation);
            retiredGeneration->generation.reset();
            --owner.retiredGenerationCount;
            auto acknowledged = retirementTracker_.AcknowledgeDestruction(retirementId);
            if (acknowledged.IsErr()) {
                return Result<PresentationRetirementServiceResult>::Err(
                    std::move(acknowledged).TakeError());
            }
            retiredGenerationRecords_.erase(retiredGeneration);
            continue;
        }

        const auto ticket =
            std::find_if(retirementRecords_.begin(), retirementRecords_.end(),
                         [retirementId](const auto& entry) {
                             return !entry.retired && entry.retirementId == retirementId;
                         });
        if (ticket == retirementRecords_.end()) {
            return Result<PresentationRetirementServiceResult>::Err(
                ErrorCode::InvalidState,
                "Vulkan retirement readiness has no matching native payload",
                ErrorSubsystem::Rendering);
        }
        const auto key = ticket->key;
        auto retiring = targetRegistry_.ResolveRetiring(
            key, "ServicePresentationTargetRetirements destruction");
        if (retiring.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(
                std::move(retiring).TakeError());
        }
        if (key.index >= targets_.size()) {
            return Result<PresentationRetirementServiceResult>::Err(
                ErrorCode::InvalidState,
                "Vulkan retirement references a target slot outside native storage",
                ErrorSubsystem::Rendering);
        }
        auto& native = targets_[key.index];
        if (native.retiredGenerationCount != 0) {
            continue;
        }
        if (native.activeGeneration != nullptr) {
            DestroyPresentFences(*native.activeGeneration);
            native.activeGeneration.reset();
        }
        if (native.surface != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(instance_, native.surface, nullptr);
            native.surface = VK_NULL_HANDLE;
        }
        native = Record{};
        if (primaryTarget_.index == key.index && primaryTarget_.generation == key.generation) {
            primaryTarget_ = {};
        }

        auto registryCompletion = targetRegistry_.CompleteRetirement(key);
        if (registryCompletion.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(
                std::move(registryCompletion).TakeError());
        }
        auto acknowledged = retirementTracker_.AcknowledgeDestruction(retirementId);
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

auto VulkanPresentationOwner::IsTargetRetired(PresentationTargetRetirementTicket ticket) const
    -> Result<bool> {
    if (!ticket.IsValid()) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "IsPresentationTargetRetired requires a valid ticket",
                                 ErrorSubsystem::Rendering);
    }
    const auto found = std::find_if(
        retirementRecords_.begin(), retirementRecords_.end(),
        [ticket](const RetirementRecord& entry) { return entry.key.serial == ticket.serial; });
    if (found == retirementRecords_.end()) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "IsPresentationTargetRetired received a stale ticket",
                                 ErrorSubsystem::Rendering);
    }
    return Result<bool>::Ok(found->retired);
}

} // namespace duct::rhi::vulkan
