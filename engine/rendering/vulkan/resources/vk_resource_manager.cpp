#include "vk_resource_manager.h"

#include "engine/rendering/vulkan/vk_common.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace duct::rhi::vulkan {

namespace {

constexpr std::size_t kPlacedRequirementCacheLimit = 256;

[[nodiscard]] auto ApproxTextureBytes(const TextureDesc& desc) noexcept -> std::uint64_t {
    const auto block = FormatBlockLayout(desc.format);
    std::uint64_t total = 0;
    for (std::uint32_t mip = 0; mip < desc.mipLevels; ++mip) {
        total += block.RowBytes(std::max(1u, desc.width >> mip)) *
                 block.Rows(std::max(1u, desc.height >> mip)) * std::max(1u, desc.depth >> mip) *
                 desc.arrayLayers;
    }
    return total * static_cast<std::uint64_t>(desc.samples);
}

} // namespace

ResourceManager::~ResourceManager() {
    Shutdown();
}

auto ResourceManager::Init(ResourceManagerInitInfo info) -> Result<void> {
    Shutdown();

    device_ = info.device;
    physicalDevice_ = info.physicalDevice;
    callbacks_ = std::move(info.callbacks);
    stagingQueueFamilies_ = info.stagingQueueFamilies;
    if (device_ == VK_NULL_HANDLE) {
        Shutdown();
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanResourceManager::Init: device is null",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (physicalDevice_ == VK_NULL_HANDLE) {
        Shutdown();
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanResourceManager::Init: physical device is null",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsPowerOfTwo(info.backingBlockAlignment)) {
        Shutdown();
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "VulkanResourceManager::Init: backing block alignment must be a power of two",
            duct::ErrorSubsystem::Rendering);
    }
    backingBlockAlignment_ = info.backingBlockAlignment;

    auto callbackResult = ValidateCallbacks();
    if (callbackResult.IsErr()) {
        Shutdown();
        return callbackResult;
    }

    info.allocatorInfo.device = device_;
    auto allocatorInit = gpuAllocator_.Init(info.allocatorInfo);
    if (allocatorInit.IsErr()) {
        Shutdown();
        return allocatorInit;
    }

    return Result<void>::Ok();
}

void ResourceManager::Shutdown() noexcept {
    for (std::uint32_t index = 0; index < buffers_.size(); ++index) {
        DestroyBufferNow(index);
    }
    buffers_.clear();
    freeBufferIndices_.clear();

    for (std::uint32_t index = 0; index < textures_.size(); ++index) {
        DestroyTextureNow(index);
    }
    textures_.clear();
    freeTextureIndices_.clear();

    for (auto& entry : backingBlocks_) {
        if (entry.inUse) {
            gpuAllocator_.Release(entry.allocation);
            entry.inUse = false;
            entry.livePlacedResourceCount = 0;
            entry.releaseRequested = false;
        }
    }
    backingBlocks_.clear();
    freeBackingBlockIndices_.clear();

    auto allocatorReset = gpuAllocator_.Reset();
    if (allocatorReset.IsErr()) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"},
                       "GPU allocator reset failed during resource manager shutdown: %.*s",
                       static_cast<int>(allocatorReset.GetError().Message().size()),
                       allocatorReset.GetError().Message().data());
    }

    for (std::uint32_t index = 0; index < samplers_.size(); ++index) {
        DestroySamplerNow(index);
    }
    samplers_.clear();
    freeSamplerIndices_.clear();
    retiredObjects_.clear();
    terminalGpuDrained_ = false;
    stagingQueueFamilies_ = {};
    bufferRequirementsCache_.clear();
    textureRequirementsCache_.clear();
    callbacks_ = {};
    backingBlockAlignment_ = 1;
    physicalDevice_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
}

auto ResourceManager::SupportsDeviceLocalHostVisible() const noexcept -> bool {
    return gpuAllocator_.SupportsDeviceLocalHostVisible();
}

auto ResourceManager::MakeBufferRequirementsCacheKey(const BufferDesc& desc,
                                                     GpuMemoryDomain domain) noexcept
    -> BufferRequirementsCacheKey {
    return BufferRequirementsCacheKey{
        .size = desc.size,
        .usage = desc.usage,
        .memoryUsage = desc.memoryUsage,
        .domain = domain,
    };
}

auto ResourceManager::MakeTextureRequirementsCacheKey(const TextureDesc& desc,
                                                      GpuMemoryDomain domain) noexcept
    -> TextureRequirementsCacheKey {
    return TextureRequirementsCacheKey{
        .width = desc.width,
        .height = desc.height,
        .depth = desc.depth,
        .mipLevels = desc.mipLevels,
        .arrayLayers = desc.arrayLayers,
        .format = desc.format,
        .dimension = desc.dimension,
        .usage = desc.usage,
        .samples = desc.samples,
        .domain = domain,
    };
}

auto ResourceManager::FindCachedPlacedBufferRequirements(const BufferDesc& desc,
                                                         GpuMemoryDomain domain) const noexcept
    -> const PlacedResourceRequirements* {
    const BufferRequirementsCacheKey key = MakeBufferRequirementsCacheKey(desc, domain);
    for (const auto& entry : bufferRequirementsCache_) {
        if (entry.key.size == key.size && entry.key.usage == key.usage &&
            entry.key.memoryUsage == key.memoryUsage && entry.key.domain == key.domain) {
            return &entry.requirements;
        }
    }
    return nullptr;
}

auto ResourceManager::FindCachedPlacedTextureRequirements(const TextureDesc& desc,
                                                          GpuMemoryDomain domain) const noexcept
    -> const PlacedResourceRequirements* {
    const TextureRequirementsCacheKey key = MakeTextureRequirementsCacheKey(desc, domain);
    for (const auto& entry : textureRequirementsCache_) {
        if (entry.key.width == key.width && entry.key.height == key.height &&
            entry.key.depth == key.depth && entry.key.mipLevels == key.mipLevels &&
            entry.key.arrayLayers == key.arrayLayers && entry.key.format == key.format &&
            entry.key.dimension == key.dimension && entry.key.usage == key.usage &&
            entry.key.samples == key.samples && entry.key.domain == key.domain) {
            return &entry.requirements;
        }
    }
    return nullptr;
}

void ResourceManager::CachePlacedBufferRequirements(
    const BufferDesc& desc, GpuMemoryDomain domain,
    const PlacedResourceRequirements& requirements) const {
    const BufferRequirementsCacheKey key = MakeBufferRequirementsCacheKey(desc, domain);
    for (auto& entry : bufferRequirementsCache_) {
        if (entry.key.size == key.size && entry.key.usage == key.usage &&
            entry.key.memoryUsage == key.memoryUsage && entry.key.domain == key.domain) {
            entry.requirements = requirements;
            return;
        }
    }
    if (bufferRequirementsCache_.size() >= kPlacedRequirementCacheLimit) {
        bufferRequirementsCache_.erase(bufferRequirementsCache_.begin());
    }
    bufferRequirementsCache_.push_back(
        BufferRequirementsCacheEntry{.key = key, .requirements = requirements});
}

void ResourceManager::CachePlacedTextureRequirements(
    const TextureDesc& desc, GpuMemoryDomain domain,
    const PlacedResourceRequirements& requirements) const {
    const TextureRequirementsCacheKey key = MakeTextureRequirementsCacheKey(desc, domain);
    for (auto& entry : textureRequirementsCache_) {
        if (entry.key.width == key.width && entry.key.height == key.height &&
            entry.key.depth == key.depth && entry.key.mipLevels == key.mipLevels &&
            entry.key.arrayLayers == key.arrayLayers && entry.key.format == key.format &&
            entry.key.dimension == key.dimension && entry.key.usage == key.usage &&
            entry.key.samples == key.samples && entry.key.domain == key.domain) {
            entry.requirements = requirements;
            return;
        }
    }
    if (textureRequirementsCache_.size() >= kPlacedRequirementCacheLimit) {
        textureRequirementsCache_.erase(textureRequirementsCache_.begin());
    }
    textureRequirementsCache_.push_back(
        TextureRequirementsCacheEntry{.key = key, .requirements = requirements});
}

void ResourceManager::MarkTerminalGpuDrain() noexcept {
    // This proof is set only after a successful drain at the untrackable-submit boundary.
    // The owning device then rejects all subsequent recording/submission.
    terminalGpuDrained_ = true;
    CollectRetired();
}

void ResourceManager::CollectRetired() {
    if (retiredObjects_.empty() || (IsDeviceLost() && !terminalGpuDrained_))
        return;
    const bool hasRecording = callbacks_.hasUnsubmittedCommands();
    const auto done = callbacks_.completedFrontier();
    const auto submitted = callbacks_.lastSubmittedFrontier();
    std::erase_if(retiredObjects_, [&](auto& object) {
        if (object.waitForRecording && !terminalGpuDrained_) {
            if (hasRecording)
                return false;
            object.frontier = Join(object.frontier, submitted);
            object.waitForRecording = false;
        }
        if (!terminalGpuDrained_ && !Completed(done, object.frontier))
            return false;
        switch (object.kind) {
        case RetiredObjectKind::Buffer:
            DestroyBufferNow(object.index);
            break;
        case RetiredObjectKind::Texture:
            DestroyTextureNow(object.index);
            break;
        case RetiredObjectKind::Sampler:
            DestroySamplerNow(object.index);
            break;
        }
        return true;
    });
}

auto ResourceManager::CaptureResourceLeakReport() const -> ResourceLeakReport {
    ResourceLeakReport report;
    for (std::uint32_t index = 0; index < buffers_.size(); ++index) {
        const auto& entry = buffers_[index];
        if (!entry.inUse || entry.backingBlock.IsValid()) {
            continue;
        }
        report.committedResources.push_back(LiveResourceRecord{
            .owner = "RHI/Vulkan",
            .handleKind = "Buffer",
            .debugName = entry.debugName,
            .bytes = entry.desc.size,
            .handleIndex = index,
            .handleGeneration = entry.generation,
            .lateDestroy = entry.retiring,
        });
    }
    for (std::uint32_t index = 0; index < textures_.size(); ++index) {
        const auto& entry = textures_[index];
        if (!entry.inUse || entry.backingBlock.IsValid()) {
            continue;
        }
        report.committedResources.push_back(LiveResourceRecord{
            .owner = "RHI/Vulkan",
            .handleKind = "Texture",
            .debugName = entry.debugName,
            .bytes = ApproxTextureBytes(entry.desc),
            .handleIndex = index,
            .handleGeneration = entry.generation,
            .lateDestroy = entry.retiring,
        });
    }
    for (std::uint32_t index = 0; index < backingBlocks_.size(); ++index) {
        const auto& entry = backingBlocks_[index];
        if (!entry.inUse) {
            continue;
        }
        report.backingResources.push_back(LiveResourceRecord{
            .owner = "RHI/Vulkan",
            .handleKind = "BackingBlock",
            .debugName = entry.debugName,
            .bytes = entry.desc.size,
            .handleIndex = index,
            .handleGeneration = entry.generation,
            .lateDestroy = entry.releaseRequested,
            .nativeBackingIdentity = reinterpret_cast<std::uintptr_t>(entry.allocation.GetMemory()),
            .nativeBackingCapacityBytes = gpuAllocator_.NativeBackingCapacity(entry.allocation),
        });
    }
    return report;
}

auto ResourceManager::CaptureMemoryBudget() const -> GpuMemoryBudgetSnapshot {
    return gpuAllocator_.CaptureMemoryBudget();
}

auto ResourceManager::CreateBuffer(const BufferDesc& desc, bool dedicated) -> Result<BufferHandle> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<BufferHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                         duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<BufferHandle>::Err(ErrorCode::DeviceLost, DeviceLostMessage("CreateBuffer"),
                                         duct::ErrorSubsystem::Rendering);
    }

    std::span<const std::uint32_t> shared;
    if (desc.persistentHostWrite && desc.usage == BufferUsage::TransferSrc &&
        stagingQueueFamilies_[0] != stagingQueueFamilies_[1])
        shared = stagingQueueFamilies_;
    DUCT_TRY_ASSIGN(auto buffer,
                    Buffer::Create(gpuAllocator_, device_, desc, 0, shared, dedicated));
    const std::string debugName = desc.debugName != nullptr ? desc.debugName : "";

    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    if (!freeBufferIndices_.empty()) {
        index = freeBufferIndices_.back();
        freeBufferIndices_.pop_back();
        generation = ++buffers_[index].generation;
        buffers_[index].buffer = std::move(buffer);
        buffers_[index].desc = desc;
        buffers_[index].debugName = debugName;
        buffers_[index].backingBlock = BackingBlockHandle{};
        buffers_[index].inUse = true;
        buffers_[index].retiring = false;
    } else {
        index = static_cast<std::uint32_t>(buffers_.size());
        buffers_.push_back(
            {std::move(buffer), generation, desc, debugName, BackingBlockHandle{}, true, false});
    }

    return Result<BufferHandle>::Ok(BufferHandle(index, generation));
}

auto ResourceManager::IsBufferReleased(BufferHandle handle) const noexcept -> bool {
    if (!handle.IsValid() || handle.index >= buffers_.size())
        return false;
    const auto& entry = buffers_[handle.index];
    return entry.generation != handle.generation &&
           (!entry.retiring || entry.generation != handle.generation + 1U);
}

void ResourceManager::DestroyBuffer(BufferHandle handle) noexcept {
    if (!handle.IsValid() || handle.index >= buffers_.size()) {
        return;
    }

    auto& entry = buffers_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring) {
        return;
    }

    ++entry.generation;
    entry.retiring = true;

    if (CanDestroyImmediately()) {
        DestroyBufferNow(handle.index);
        return;
    }

    QueueRetiredObject(RetiredObjectKind::Buffer, handle.index);
}

auto ResourceManager::GetPlacedBufferRequirements(const BufferDesc& desc,
                                                  GpuMemoryDomain domain) const
    -> Result<PlacedResourceRequirements> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<PlacedResourceRequirements>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<PlacedResourceRequirements>::Err(
            ErrorCode::DeviceLost, DeviceLostMessage("GetPlacedBufferRequirements"),
            duct::ErrorSubsystem::Rendering);
    }
    if (HasAnyFlag(desc.usage, BufferUsage::DeviceAddressable) &&
        !gpuAllocator_.SupportsBufferDeviceAddress()) {
        return Result<PlacedResourceRequirements>::Err(
            ErrorCode::InvalidData,
            "Vulkan GetPlacedBufferRequirements: DeviceAddressable usage requires "
            "bufferDeviceAddress support",
            duct::ErrorSubsystem::Rendering);
    }

    auto createInfo = MakeBufferCreateInfo(desc);
    if (createInfo.IsErr()) {
        return Result<PlacedResourceRequirements>::Err(std::move(createInfo).TakeError());
    }
    if (const auto* cached = FindCachedPlacedBufferRequirements(desc, domain); cached != nullptr) {
        return Result<PlacedResourceRequirements>::Ok(*cached);
    }

    VkBuffer buffer = VK_NULL_HANDLE;
    const VkResult createResult = vkCreateBuffer(device_, &createInfo.Unwrap(), nullptr, &buffer);
    if (createResult != VK_SUCCESS) {
        return Result<PlacedResourceRequirements>::Err(MakeVkError("vkCreateBuffer", createResult));
    }

    VkMemoryDedicatedRequirements dedicated{.sType =
                                                VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS};
    VkMemoryRequirements2 queried{.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2,
                                  .pNext = &dedicated};
    const VkBufferMemoryRequirementsInfo2 info{
        .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_REQUIREMENTS_INFO_2, .buffer = buffer};
    vkGetBufferMemoryRequirements2(device_, &info, &queried);
    const auto& nativeRequirements = queried.memoryRequirements;
    vkDestroyBuffer(device_, buffer, nullptr);

    auto coherency =
        gpuAllocator_.GetMappingCoherencyForRequirements(nativeRequirements.memoryTypeBits, domain);
    if (coherency.IsErr()) {
        return Result<PlacedResourceRequirements>::Err(std::move(coherency).TakeError());
    }

    PlacedResourceRequirements requirements{
        .resourceKind = PlacedResourceKind::Buffer,
        .requiredAllocationSize = static_cast<std::uint64_t>(nativeRequirements.size),
        .requiredAllocationAlignment = static_cast<std::uint64_t>(nativeRequirements.alignment),
        .memoryCompatibilityMask = nativeRequirements.memoryTypeBits,
        .backingBlockAlignment =
            (std::max)(static_cast<std::uint64_t>(nativeRequirements.alignment),
                       backingBlockAlignment_),
        .domain = domain,
        .mappingCoherency = coherency.Unwrap(),
        .budgetClass = GpuMemoryBudgetClassForMemoryDomain(domain),
        .requiresDedicatedAllocation = dedicated.requiresDedicatedAllocation == VK_TRUE,
        .prefersDedicatedAllocation = dedicated.prefersDedicatedAllocation == VK_TRUE,
        .requiresDeviceAddress = HasAnyFlag(desc.usage, BufferUsage::DeviceAddressable),
    };
    DUCT_TRY(Validate(requirements));
    CachePlacedBufferRequirements(desc, domain, requirements);
    return Result<PlacedResourceRequirements>::Ok(requirements);
}

auto ResourceManager::GetPlacedTextureRequirements(const TextureDesc& desc,
                                                   GpuMemoryDomain domain) const
    -> Result<PlacedResourceRequirements> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<PlacedResourceRequirements>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<PlacedResourceRequirements>::Err(
            ErrorCode::DeviceLost, DeviceLostMessage("GetPlacedTextureRequirements"),
            duct::ErrorSubsystem::Rendering);
    }

    auto createInfo = MakeImageCreateInfo(desc, true);
    if (createInfo.IsErr()) {
        return Result<PlacedResourceRequirements>::Err(std::move(createInfo).TakeError());
    }
    if (const auto* cached = FindCachedPlacedTextureRequirements(desc, domain); cached != nullptr) {
        return Result<PlacedResourceRequirements>::Ok(*cached);
    }

    VkImage image = VK_NULL_HANDLE;
    const VkResult createResult = vkCreateImage(device_, &createInfo.Unwrap(), nullptr, &image);
    if (createResult != VK_SUCCESS) {
        return Result<PlacedResourceRequirements>::Err(MakeVkError("vkCreateImage", createResult));
    }

    VkMemoryDedicatedRequirements dedicated{.sType =
                                                VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS};
    VkMemoryRequirements2 queried{.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2,
                                  .pNext = &dedicated};
    const VkImageMemoryRequirementsInfo2 info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2, .image = image};
    vkGetImageMemoryRequirements2(device_, &info, &queried);
    const auto& nativeRequirements = queried.memoryRequirements;
    vkDestroyImage(device_, image, nullptr);

    auto coherency =
        gpuAllocator_.GetMappingCoherencyForRequirements(nativeRequirements.memoryTypeBits, domain);
    if (coherency.IsErr()) {
        return Result<PlacedResourceRequirements>::Err(std::move(coherency).TakeError());
    }

    PlacedResourceRequirements requirements{
        .resourceKind = PlacedResourceKind::Texture,
        .requiredAllocationSize = static_cast<std::uint64_t>(nativeRequirements.size),
        .requiredAllocationAlignment = static_cast<std::uint64_t>(nativeRequirements.alignment),
        .memoryCompatibilityMask = nativeRequirements.memoryTypeBits,
        .backingBlockAlignment =
            (std::max)(static_cast<std::uint64_t>(nativeRequirements.alignment),
                       backingBlockAlignment_),
        .domain = domain,
        .mappingCoherency = coherency.Unwrap(),
        .budgetClass = GpuMemoryBudgetClassForMemoryDomain(domain),
        .requiresDedicatedAllocation = dedicated.requiresDedicatedAllocation == VK_TRUE,
        .prefersDedicatedAllocation = dedicated.prefersDedicatedAllocation == VK_TRUE,
    };
    DUCT_TRY(Validate(requirements));
    CachePlacedTextureRequirements(desc, domain, requirements);
    return Result<PlacedResourceRequirements>::Ok(requirements);
}

auto ResourceManager::MergePlacedRequirements(
    std::span<const PlacedResourceRequirements> requirements) const
    -> Result<MergedBackingRequirement> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<MergedBackingRequirement>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<MergedBackingRequirement>::Err(ErrorCode::DeviceLost,
                                                     DeviceLostMessage("MergePlacedRequirements"),
                                                     duct::ErrorSubsystem::Rendering);
    }
    if (requirements.empty()) {
        return Result<MergedBackingRequirement>::Err(
            ErrorCode::InvalidData, "MergePlacedRequirements: requirements must not be empty",
            duct::ErrorSubsystem::Rendering);
    }

    for (const auto& member : requirements)
        DUCT_TRY(Validate(member));
    const auto& first = requirements.front();
    MergedBackingRequirement merged{
        .compatible = true,
        .allowedKinds = first.resourceKind,
        .requiredAllocationSize = first.requiredAllocationSize,
        .requiredAllocationAlignment = first.requiredAllocationAlignment,
        .memoryCompatibilityMask = first.memoryCompatibilityMask,
        .backingBlockAlignment = first.backingBlockAlignment,
        .domain = first.domain,
        .mappingCoherency = first.mappingCoherency,
        .budgetClass = first.budgetClass,
        .memberCount = requirements.size(),
        .requiresDedicatedAllocation = first.requiresDedicatedAllocation,
    };
    const auto rejected = [](const char* reason) {
        return Result<MergedBackingRequirement>::Ok({.rejectionReason = reason});
    };
    for (const auto& member : requirements.subspan(1)) {
        if (merged.requiresDedicatedAllocation || member.requiresDedicatedAllocation)
            return rejected("Vulkan resource requires a dedicated native allocation");
        if (member.domain != first.domain || member.mappingCoherency != first.mappingCoherency ||
            member.budgetClass != first.budgetClass ||
            member.requiresDeviceAddress != first.requiresDeviceAddress)
            return rejected("Vulkan memory domain, mapping, budget or device address mismatch");
        merged.allowedKinds = merged.allowedKinds | member.resourceKind;
        merged.memoryCompatibilityMask &= member.memoryCompatibilityMask;
        merged.requiredAllocationSize =
            (std::max)(merged.requiredAllocationSize, member.requiredAllocationSize);
        merged.requiredAllocationAlignment =
            (std::max)(merged.requiredAllocationAlignment, member.requiredAllocationAlignment);
        merged.backingBlockAlignment =
            (std::max)(merged.backingBlockAlignment, member.backingBlockAlignment);
    }
    merged.memoryCompatibilityMask =
        gpuAllocator_.GetCompatibleMemoryTypes(merged.memoryCompatibilityMask, first.domain);
    if (!merged.memoryCompatibilityMask)
        return rejected("Vulkan memoryTypeBits intersection has no type for the allocation domain");
    if (merged.allowedKinds == (PlacedResourceKind::Buffer | PlacedResourceKind::Texture)) {
        merged.linearOptimalGranularity = backingBlockAlignment_;
        merged.backingBlockAlignment =
            (std::max)(merged.backingBlockAlignment, backingBlockAlignment_);
    }
    DUCT_TRY(Validate(merged));
    return Result<MergedBackingRequirement>::Ok(merged);
}

auto ResourceManager::AllocateBackingBlock(const BackingBlockDesc& desc)
    -> Result<BackingBlockHandle> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<BackingBlockHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                               duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<BackingBlockHandle>::Err(ErrorCode::DeviceLost,
                                               DeviceLostMessage("AllocateBackingBlock"),
                                               duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY(Validate(desc));
    auto allocationResult = gpuAllocator_.AllocateBackingBlock(desc);
    if (allocationResult.IsErr()) {
        return Result<BackingBlockHandle>::Err(std::move(allocationResult).TakeError());
    }

    BackingBlockEntry entry;
    entry.allocation = std::move(allocationResult).Unwrap();
    entry.desc = desc;
    entry.debugName = desc.debugName != nullptr ? desc.debugName : "";
    entry.inUse = true;

    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    if (!freeBackingBlockIndices_.empty()) {
        index = freeBackingBlockIndices_.back();
        freeBackingBlockIndices_.pop_back();
        generation = ++backingBlocks_[index].generation;
        entry.generation = generation;
        backingBlocks_[index] = std::move(entry);
    } else {
        index = static_cast<std::uint32_t>(backingBlocks_.size());
        entry.generation = generation;
        backingBlocks_.push_back(std::move(entry));
    }
    return Result<BackingBlockHandle>::Ok(BackingBlockHandle(index, generation));
}

void ResourceManager::ReleaseBackingBlock(BackingBlockHandle handle) noexcept {
    if (!handle.IsValid() || handle.index >= backingBlocks_.size()) {
        return;
    }
    auto& entry = backingBlocks_[handle.index];
    if (!entry.inUse || entry.generation != handle.generation) {
        return;
    }
    if (entry.livePlacedResourceCount != 0) {
        entry.releaseRequested = true;
        return;
    }
    ReleaseBackingBlockNow(handle.index);
}

auto ResourceManager::IsBackingBlockReleased(BackingBlockHandle handle) const noexcept -> bool {
    return handle.IsValid() && handle.index < backingBlocks_.size() &&
           backingBlocks_[handle.index].generation != handle.generation;
}

auto ResourceManager::CreatePlacedBuffer(const PlacedBufferDesc& desc) -> Result<BufferHandle> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<BufferHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                         duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<BufferHandle>::Err(ErrorCode::DeviceLost,
                                         DeviceLostMessage("CreatePlacedBuffer"),
                                         duct::ErrorSubsystem::Rendering);
    }
    if (desc.requiresDedicatedAllocation) {
        if (desc.backingBlock.IsValid() || desc.offset != 0 || desc.physicalAliasingEnabled)
            return Result<BufferHandle>::Err(ErrorCode::InvalidData,
                                             "Dedicated Vulkan buffer cannot alias a backing block",
                                             ErrorSubsystem::Rendering);
        DUCT_TRY_ASSIGN(const auto requirements,
                        GetPlacedBufferRequirements(desc.buffer, GpuMemoryDomain::TransientFrame));
        DUCT_TRY(ValidatePlacedAllocationRequirements(
            desc.requiredAllocationSize, desc.requiredAllocationAlignment, desc.memoryTypeBits,
            requirements, PlacedResourceKind::Buffer, "CreatePlacedBuffer dedicated allocation"));
        return CreateBuffer(desc.buffer, true);
    }
    if (!desc.backingBlock.IsValid() || desc.backingBlock.index >= backingBlocks_.size()) {
        return Result<BufferHandle>::Err(ErrorCode::InvalidData,
                                         "CreatePlacedBuffer: backing block handle is invalid",
                                         duct::ErrorSubsystem::Rendering);
    }
    auto& backing = backingBlocks_[desc.backingBlock.index];
    if (!backing.inUse || backing.generation != desc.backingBlock.generation ||
        backing.releaseRequested) {
        return Result<BufferHandle>::Err(ErrorCode::InvalidData,
                                         "CreatePlacedBuffer: backing block is stale or retiring",
                                         duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY(Validate(desc, backing.desc));
    auto requirements = GetPlacedBufferRequirements(desc.buffer, backing.desc.domain);
    if (requirements.IsErr()) {
        return Result<BufferHandle>::Err(std::move(requirements).TakeError());
    }
    if (requirements.Unwrap().requiresDedicatedAllocation ||
        (requirements.Unwrap().memoryCompatibilityMask &
         (1u << backing.allocation.GetMemoryTypeIndex())) == 0)
        return Result<BufferHandle>::Err(
            ErrorCode::InvalidData,
            "Vulkan placed object requires dedicated memory or rejects this memory type",
            ErrorSubsystem::Rendering);
    auto requirementValidation = ValidatePlacedAllocationRequirements(
        desc.requiredAllocationSize, desc.requiredAllocationAlignment, desc.memoryTypeBits,
        requirements.Unwrap(), PlacedResourceKind::Buffer, "CreatePlacedBuffer");
    if (requirementValidation.IsErr()) {
        return Result<BufferHandle>::Err(std::move(requirementValidation).TakeError());
    }

    auto bufferResult =
        Buffer::CreatePlaced(gpuAllocator_, device_, backing.allocation, desc.offset, desc.buffer);
    if (bufferResult.IsErr()) {
        return Result<BufferHandle>::Err(std::move(bufferResult).TakeError());
    }
    auto buffer = std::move(bufferResult).Unwrap();
    const std::string debugName = desc.buffer.debugName != nullptr ? desc.buffer.debugName : "";

    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    if (!freeBufferIndices_.empty()) {
        index = freeBufferIndices_.back();
        freeBufferIndices_.pop_back();
        generation = ++buffers_[index].generation;
        buffers_[index].buffer = std::move(buffer);
        buffers_[index].desc = desc.buffer;
        buffers_[index].debugName = debugName;
        buffers_[index].backingBlock = desc.backingBlock;
        buffers_[index].inUse = true;
        buffers_[index].retiring = false;
    } else {
        index = static_cast<std::uint32_t>(buffers_.size());
        buffers_.push_back({std::move(buffer), generation, desc.buffer, debugName,
                            desc.backingBlock, true, false});
    }
    ++backing.livePlacedResourceCount;
    return Result<BufferHandle>::Ok(BufferHandle(index, generation));
}

auto ResourceManager::CreatePlacedTexture(const PlacedTextureDesc& desc) -> Result<TextureHandle> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<TextureHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                          duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<TextureHandle>::Err(ErrorCode::DeviceLost,
                                          DeviceLostMessage("CreatePlacedTexture"),
                                          duct::ErrorSubsystem::Rendering);
    }
    if (desc.requiresDedicatedAllocation) {
        if (desc.backingBlock.IsValid() || desc.offset != 0 || desc.physicalAliasingEnabled)
            return Result<TextureHandle>::Err(
                ErrorCode::InvalidData, "Dedicated Vulkan texture cannot alias a backing block",
                ErrorSubsystem::Rendering);
        DUCT_TRY_ASSIGN(
            const auto requirements,
            GetPlacedTextureRequirements(desc.texture, GpuMemoryDomain::TransientFrame));
        DUCT_TRY(ValidatePlacedAllocationRequirements(
            desc.requiredAllocationSize, desc.requiredAllocationAlignment, desc.memoryTypeBits,
            requirements, PlacedResourceKind::Texture, "CreatePlacedTexture dedicated allocation"));
        return CreateTexture(desc.texture, true);
    }
    if (!desc.backingBlock.IsValid() || desc.backingBlock.index >= backingBlocks_.size()) {
        return Result<TextureHandle>::Err(ErrorCode::InvalidData,
                                          "CreatePlacedTexture: backing block handle is invalid",
                                          duct::ErrorSubsystem::Rendering);
    }
    auto& backing = backingBlocks_[desc.backingBlock.index];
    if (!backing.inUse || backing.generation != desc.backingBlock.generation ||
        backing.releaseRequested) {
        return Result<TextureHandle>::Err(ErrorCode::InvalidData,
                                          "CreatePlacedTexture: backing block is stale or retiring",
                                          duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY(Validate(desc, backing.desc));
    auto requirements = GetPlacedTextureRequirements(desc.texture, backing.desc.domain);
    if (requirements.IsErr()) {
        return Result<TextureHandle>::Err(std::move(requirements).TakeError());
    }
    if (requirements.Unwrap().requiresDedicatedAllocation ||
        (requirements.Unwrap().memoryCompatibilityMask &
         (1u << backing.allocation.GetMemoryTypeIndex())) == 0)
        return Result<TextureHandle>::Err(
            ErrorCode::InvalidData,
            "Vulkan placed object requires dedicated memory or rejects this memory type",
            ErrorSubsystem::Rendering);
    auto requirementValidation = ValidatePlacedAllocationRequirements(
        desc.requiredAllocationSize, desc.requiredAllocationAlignment, desc.memoryTypeBits,
        requirements.Unwrap(), PlacedResourceKind::Texture, "CreatePlacedTexture");
    if (requirementValidation.IsErr()) {
        return Result<TextureHandle>::Err(std::move(requirementValidation).TakeError());
    }

    auto textureResult = Texture::CreatePlaced(gpuAllocator_, device_, backing.allocation,
                                               desc.offset, desc.texture);
    if (textureResult.IsErr()) {
        return Result<TextureHandle>::Err(std::move(textureResult).TakeError());
    }
    auto texture = std::move(textureResult).Unwrap();

    TextureDesc storedDesc = desc.texture;
    storedDesc.debugName = nullptr;
    const std::string debugName = desc.texture.debugName ? desc.texture.debugName : "";

    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    if (!freeTextureIndices_.empty()) {
        index = freeTextureIndices_.back();
        freeTextureIndices_.pop_back();
        generation = ++textures_[index].generation;
        textures_[index].texture = std::move(texture);
        textures_[index].desc = storedDesc;
        textures_[index].debugName = debugName;
        textures_[index].backingBlock = desc.backingBlock;
        textures_[index].layout = VK_IMAGE_LAYOUT_UNDEFINED;
        textures_[index].inUse = true;
        textures_[index].retiring = false;
    } else {
        index = static_cast<std::uint32_t>(textures_.size());
        TextureEntry entry;
        entry.texture = std::move(texture);
        entry.generation = generation;
        entry.desc = storedDesc;
        entry.debugName = debugName;
        entry.backingBlock = desc.backingBlock;
        entry.layout = VK_IMAGE_LAYOUT_UNDEFINED;
        entry.inUse = true;
        textures_.push_back(std::move(entry));
    }
    ++backing.livePlacedResourceCount;
    return Result<TextureHandle>::Ok(TextureHandle(index, generation));
}

auto ResourceManager::GetBuffer(BufferHandle handle) -> Result<std::reference_wrapper<Buffer>> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<std::reference_wrapper<Buffer>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid()) {
        return Result<std::reference_wrapper<Buffer>>::Err(
            ErrorCode::InvalidData, "Invalid buffer handle", duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<std::reference_wrapper<Buffer>>::Err(
            ErrorCode::DeviceLost, DeviceLostMessage("GetBuffer"), duct::ErrorSubsystem::Rendering);
    }
    if (handle.index >= buffers_.size()) {
        return Result<std::reference_wrapper<Buffer>>::Err(ErrorCode::InvalidData,
                                                           "Buffer handle index is out of range",
                                                           duct::ErrorSubsystem::Rendering);
    }
    auto& entry = buffers_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring ||
        !entry.buffer.IsValid()) {
        return Result<std::reference_wrapper<Buffer>>::Err(ErrorCode::InvalidData,
                                                           "Buffer handle is stale or destroyed",
                                                           duct::ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<Buffer>>::Ok(std::ref(entry.buffer));
}

auto ResourceManager::GetBufferInfo(BufferHandle handle) const -> Result<BufferInfo> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<BufferInfo>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                       duct::ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid()) {
        return Result<BufferInfo>::Err(ErrorCode::InvalidData, "GetBufferInfo: invalid handle",
                                       duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<BufferInfo>::Err(ErrorCode::DeviceLost, DeviceLostMessage("GetBufferInfo"),
                                       duct::ErrorSubsystem::Rendering);
    }
    if (handle.index >= buffers_.size()) {
        return Result<BufferInfo>::Err(ErrorCode::InvalidData,
                                       "GetBufferInfo: handle index out of range",
                                       duct::ErrorSubsystem::Rendering);
    }
    const auto& entry = buffers_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring) {
        return Result<BufferInfo>::Err(ErrorCode::InvalidData, "GetBufferInfo: stale handle",
                                       duct::ErrorSubsystem::Rendering);
    }

    return Result<BufferInfo>::Ok(BufferInfo{
        .size = entry.desc.size,
        .usage = entry.desc.usage,
        .memoryUsage = entry.desc.memoryUsage,
    });
}

auto ResourceManager::WriteBuffer(BufferHandle handle, std::uint64_t offset,
                                  std::span<const std::byte> data) -> Result<void> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: invalid handle",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, DeviceLostMessage("WriteBuffer"),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (handle.index >= buffers_.size()) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: handle index out of range",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto& entry = buffers_[handle.index];
    if (entry.generation != handle.generation) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: stale handle",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (data.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: empty data span",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (offset + data.size() < offset) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: offset + size overflow",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (offset + data.size() > entry.desc.size) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: write exceeds buffer size",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!entry.buffer.IsMappable()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WriteBuffer: buffer is GPU-only, use CopyBuffer instead",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto mapResult = entry.buffer.Map();
    if (mapResult.IsErr()) {
        return Result<void>::Err(std::move(mapResult).TakeError());
    }

    auto* mappedPtr = static_cast<std::byte*>(mapResult.Unwrap()) + offset;
    std::memcpy(mappedPtr, data.data(), data.size());
    if (!entry.desc.persistentHostWrite) {
        entry.buffer.Unmap();
    }

    return Result<void>::Ok();
}

auto ResourceManager::CreateTexture(const TextureDesc& desc, bool dedicated)
    -> Result<TextureHandle> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<TextureHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                          duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<TextureHandle>::Err(ErrorCode::DeviceLost, DeviceLostMessage("CreateTexture"),
                                          duct::ErrorSubsystem::Rendering);
    }

    DUCT_TRY_ASSIGN(auto texture, Texture::Create(gpuAllocator_, device_, desc, dedicated));

    TextureDesc storedDesc = desc;
    storedDesc.debugName = nullptr;
    const std::string debugName = desc.debugName ? desc.debugName : "";

    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    if (!freeTextureIndices_.empty()) {
        index = freeTextureIndices_.back();
        freeTextureIndices_.pop_back();
        generation = ++textures_[index].generation;
        textures_[index].texture = std::move(texture);
        textures_[index].desc = storedDesc;
        textures_[index].debugName = debugName;
        textures_[index].backingBlock = BackingBlockHandle{};
        textures_[index].layout = VK_IMAGE_LAYOUT_UNDEFINED;
        textures_[index].inUse = true;
        textures_[index].retiring = false;
    } else {
        index = static_cast<std::uint32_t>(textures_.size());
        TextureEntry entry;
        entry.texture = std::move(texture);
        entry.generation = generation;
        entry.desc = storedDesc;
        entry.debugName = debugName;
        entry.layout = VK_IMAGE_LAYOUT_UNDEFINED;
        entry.inUse = true;
        textures_.push_back(std::move(entry));
    }

    return Result<TextureHandle>::Ok(TextureHandle(index, generation));
}

void ResourceManager::DestroyTexture(TextureHandle handle) noexcept {
    if (!handle.IsValid() || handle.index >= textures_.size()) {
        return;
    }

    auto& entry = textures_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring) {
        return;
    }

    ++entry.generation;
    entry.retiring = true;

    if (CanDestroyImmediately()) {
        DestroyTextureNow(handle.index);
        return;
    }

    QueueRetiredObject(RetiredObjectKind::Texture, handle.index);
}

auto ResourceManager::IsTextureReleased(TextureHandle handle) const noexcept -> bool {
    if (!handle.IsValid() || handle.index >= textures_.size())
        return false;
    const auto& entry = textures_[handle.index];
    return entry.generation != handle.generation &&
           (!entry.retiring || entry.generation != handle.generation + 1U);
}

auto ResourceManager::GetTexture(TextureHandle handle) -> Result<std::reference_wrapper<Texture>> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<std::reference_wrapper<Texture>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid()) {
        return Result<std::reference_wrapper<Texture>>::Err(
            ErrorCode::InvalidData, "Invalid texture handle", duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<std::reference_wrapper<Texture>>::Err(ErrorCode::DeviceLost,
                                                            DeviceLostMessage("GetTexture"),
                                                            duct::ErrorSubsystem::Rendering);
    }
    if (handle.index >= textures_.size()) {
        return Result<std::reference_wrapper<Texture>>::Err(ErrorCode::InvalidData,
                                                            "Texture handle index is out of range",
                                                            duct::ErrorSubsystem::Rendering);
    }
    auto& entry = textures_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring ||
        !entry.texture.IsValid()) {
        return Result<std::reference_wrapper<Texture>>::Err(ErrorCode::InvalidData,
                                                            "Texture handle is stale or destroyed",
                                                            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<Texture>>::Ok(std::ref(entry.texture));
}

auto ResourceManager::GetTextureInfo(TextureHandle handle) const -> Result<TextureInfo> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<TextureInfo>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                        duct::ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid()) {
        return Result<TextureInfo>::Err(ErrorCode::InvalidData, "GetTextureInfo: invalid handle",
                                        duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<TextureInfo>::Err(ErrorCode::DeviceLost, DeviceLostMessage("GetTextureInfo"),
                                        duct::ErrorSubsystem::Rendering);
    }
    if (handle.index >= textures_.size()) {
        return Result<TextureInfo>::Err(ErrorCode::InvalidData,
                                        "GetTextureInfo: handle index out of range",
                                        duct::ErrorSubsystem::Rendering);
    }

    const auto& entry = textures_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring) {
        return Result<TextureInfo>::Err(ErrorCode::InvalidData,
                                        "GetTextureInfo: stale or destroyed handle",
                                        duct::ErrorSubsystem::Rendering);
    }
    return Result<TextureInfo>::Ok(TextureInfo{
        .width = entry.desc.width,
        .height = entry.desc.height,
        .depth = entry.desc.depth,
        .mipLevels = entry.desc.mipLevels,
        .arrayLayers = entry.desc.arrayLayers,
        .format = entry.desc.format,
        .dimension = entry.desc.dimension,
        .usage = entry.desc.usage,
        .samples = entry.desc.samples,
    });
}

auto ResourceManager::GetTextureLayout(TextureHandle handle) const -> Result<VkImageLayout> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<VkImageLayout>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                          duct::ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid()) {
        return Result<VkImageLayout>::Err(ErrorCode::InvalidData,
                                          "GetTextureLayout: invalid handle",
                                          duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<VkImageLayout>::Err(ErrorCode::DeviceLost,
                                          DeviceLostMessage("GetTextureLayout"),
                                          duct::ErrorSubsystem::Rendering);
    }
    if (handle.index >= textures_.size()) {
        return Result<VkImageLayout>::Err(ErrorCode::InvalidData,
                                          "GetTextureLayout: handle index out of range",
                                          duct::ErrorSubsystem::Rendering);
    }

    const auto& entry = textures_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring) {
        return Result<VkImageLayout>::Err(ErrorCode::InvalidData,
                                          "GetTextureLayout: stale or destroyed handle",
                                          duct::ErrorSubsystem::Rendering);
    }
    return Result<VkImageLayout>::Ok(entry.layout);
}

void ResourceManager::SetTextureLayout(TextureHandle handle, VkImageLayout layout) noexcept {
    if (device_ == VK_NULL_HANDLE) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"},
                       "SetTextureLayout called before resource manager initialization");
        DUCT_ASSERT(false, "SetTextureLayout requires an initialized resource manager");
        return;
    }
    if (!handle.IsValid() || handle.index >= textures_.size()) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"},
                       "SetTextureLayout received invalid texture handle: index=%u generation=%u",
                       handle.index, handle.generation);
        DUCT_ASSERT(false, "SetTextureLayout requires a valid texture handle");
        return;
    }
    auto& entry = textures_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"},
                       "SetTextureLayout received stale texture handle: index=%u generation=%u",
                       handle.index, handle.generation);
        DUCT_ASSERT(false, "SetTextureLayout requires a live texture handle");
        return;
    }
    entry.layout = layout;
}

auto ResourceManager::CreateSampler(const SamplerDesc& desc) -> Result<SamplerHandle> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<SamplerHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                          duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<SamplerHandle>::Err(ErrorCode::DeviceLost, DeviceLostMessage("CreateSampler"),
                                          duct::ErrorSubsystem::Rendering);
    }

    DUCT_TRY_ASSIGN(auto sampler, Sampler::Create(physicalDevice_, device_, desc));

    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    if (!freeSamplerIndices_.empty()) {
        index = freeSamplerIndices_.back();
        freeSamplerIndices_.pop_back();
        generation = ++samplers_[index].generation;
        samplers_[index].sampler = std::move(sampler);
        samplers_[index].inUse = true;
        samplers_[index].retiring = false;
    } else {
        index = static_cast<std::uint32_t>(samplers_.size());
        samplers_.push_back({std::move(sampler), generation, true, false});
    }

    return Result<SamplerHandle>::Ok(SamplerHandle(index, generation));
}

void ResourceManager::DestroySampler(SamplerHandle handle) noexcept {
    if (!handle.IsValid() || handle.index >= samplers_.size()) {
        return;
    }

    auto& entry = samplers_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring) {
        return;
    }

    ++entry.generation;
    entry.retiring = true;

    if (CanDestroyImmediately()) {
        DestroySamplerNow(handle.index);
        return;
    }

    QueueRetiredObject(RetiredObjectKind::Sampler, handle.index);
}

auto ResourceManager::GetSampler(SamplerHandle handle) -> Result<std::reference_wrapper<Sampler>> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<std::reference_wrapper<Sampler>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid()) {
        return Result<std::reference_wrapper<Sampler>>::Err(
            ErrorCode::InvalidData, "Invalid sampler handle", duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<std::reference_wrapper<Sampler>>::Err(ErrorCode::DeviceLost,
                                                            DeviceLostMessage("GetSampler"),
                                                            duct::ErrorSubsystem::Rendering);
    }
    if (handle.index >= samplers_.size()) {
        return Result<std::reference_wrapper<Sampler>>::Err(ErrorCode::InvalidData,
                                                            "Sampler handle index is out of range",
                                                            duct::ErrorSubsystem::Rendering);
    }
    auto& entry = samplers_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring) {
        return Result<std::reference_wrapper<Sampler>>::Err(ErrorCode::InvalidData,
                                                            "Sampler handle is stale or destroyed",
                                                            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<Sampler>>::Ok(std::ref(entry.sampler));
}

auto ResourceManager::ValidateCallbacks() const -> Result<void> {
    if (!callbacks_.isDeviceLost || !callbacks_.deviceLostMessage ||
        !callbacks_.hasUnsubmittedCommands || !callbacks_.lastSubmittedFrontier ||
        !callbacks_.completedFrontier) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanResourceManager::Init: missing required callback",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto ResourceManager::IsDeviceLost() const noexcept -> bool {
    return callbacks_.isDeviceLost();
}

auto ResourceManager::DeviceLostMessage(const char* operation) const -> std::string {
    return callbacks_.deviceLostMessage(operation);
}

auto ResourceManager::CanDestroyImmediately() const noexcept -> bool {
    return terminalGpuDrained_ ||
           (!IsDeviceLost() && !callbacks_.hasUnsubmittedCommands() &&
            Completed(callbacks_.completedFrontier(), callbacks_.lastSubmittedFrontier()));
}

void ResourceManager::DestroyBufferNow(std::uint32_t index) noexcept {
    if (index >= buffers_.size()) {
        return;
    }

    auto& entry = buffers_[index];
    if (!entry.inUse && !entry.buffer.IsValid()) {
        return;
    }

    entry.buffer = Buffer{};
    entry.desc = BufferDesc{};
    entry.debugName.clear();
    ReleasePlacedBackingReference(entry.backingBlock, "DestroyBuffer");
    entry.backingBlock = BackingBlockHandle{};
    entry.inUse = false;
    entry.retiring = false;
    freeBufferIndices_.push_back(index);
}

void ResourceManager::DestroyTextureNow(std::uint32_t index) noexcept {
    if (index >= textures_.size()) {
        return;
    }

    auto& entry = textures_[index];
    if (!entry.inUse && !entry.texture.IsValid()) {
        return;
    }

    entry.texture = Texture{};
    entry.desc = TextureDesc{};
    entry.debugName.clear();
    ReleasePlacedBackingReference(entry.backingBlock, "DestroyTexture");
    entry.backingBlock = BackingBlockHandle{};
    entry.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    entry.inUse = false;
    entry.retiring = false;
    freeTextureIndices_.push_back(index);
}

void ResourceManager::DestroySamplerNow(std::uint32_t index) noexcept {
    if (index >= samplers_.size()) {
        return;
    }

    auto& entry = samplers_[index];
    if (!entry.inUse && !entry.sampler.IsValid()) {
        return;
    }

    entry.sampler = Sampler{};
    entry.inUse = false;
    entry.retiring = false;
    freeSamplerIndices_.push_back(index);
}

void ResourceManager::ReleaseBackingBlockNow(std::uint32_t index) noexcept {
    if (index >= backingBlocks_.size()) {
        return;
    }
    auto& entry = backingBlocks_[index];
    if (!entry.inUse || entry.livePlacedResourceCount != 0) {
        return;
    }
    gpuAllocator_.Release(entry.allocation);
    entry.desc = BackingBlockDesc{};
    entry.debugName.clear();
    entry.inUse = false;
    entry.releaseRequested = false;
    ++entry.generation;
    freeBackingBlockIndices_.push_back(index);
}

void ResourceManager::QueueRetiredObject(RetiredObjectKind kind, std::uint32_t index) {
    retiredObjects_.push_back(
        {kind, index, callbacks_.lastSubmittedFrontier(), callbacks_.hasUnsubmittedCommands()});
}

void ResourceManager::ReleasePlacedBackingReference(BackingBlockHandle backingBlock,
                                                    const char* operation) noexcept {
    if (!backingBlock.IsValid()) {
        return;
    }
    if (backingBlock.index >= backingBlocks_.size()) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"},
                       "%s found placed resource backing index out of range: index=%u", operation,
                       backingBlock.index);
        DUCT_ASSERT(false, "Placed resource backing index must remain valid until release");
        return;
    }
    auto& backing = backingBlocks_[backingBlock.index];
    if (!backing.inUse || backing.generation != backingBlock.generation) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"},
                       "%s found stale placed resource backing reference: index=%u generation=%u",
                       operation, backingBlock.index, backingBlock.generation);
        DUCT_ASSERT(false,
                    "Placed resource backing reference must not become stale before release");
        return;
    }
    if (backing.livePlacedResourceCount == 0) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"},
                       "%s found backing block live count underflow: index=%u name=%s", operation,
                       backingBlock.index,
                       backing.debugName.empty() ? "(unnamed)" : backing.debugName.c_str());
        DUCT_ASSERT(false, "Placed resource backing live count must not underflow");
        return;
    }
    --backing.livePlacedResourceCount;
    if (backing.livePlacedResourceCount == 0 && backing.releaseRequested) {
        ReleaseBackingBlockNow(backingBlock.index);
    }
}

} // namespace duct::rhi::vulkan
