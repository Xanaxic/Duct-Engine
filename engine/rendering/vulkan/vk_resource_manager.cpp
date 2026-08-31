#include "vk_resource_manager.h"

#include "vk_common.h"

#include "engine/core/error/assert.h"
#include "engine/core/log/log.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace duct::rhi::vulkan {

namespace {

constexpr std::size_t kPlacedRequirementCacheLimit = 256;

[[nodiscard]] auto ApproxTextureBytes(const TextureDesc& desc) noexcept -> std::uint64_t {
    std::uint64_t bytesPerTexel = 0;
    switch (desc.format) {
    case Format::B8G8R8A8_UNorm:
    case Format::R8G8B8A8_UNorm:
    case Format::B8G8R8A8_SRGB:
    case Format::R8G8B8A8_SRGB:
    case Format::R16G16_SFloat:
    case Format::D32_SFloat:
        bytesPerTexel = 4;
        break;
    case Format::D16_UNorm:
        bytesPerTexel = 2;
        break;
    case Format::R16G16B16A16_SFloat:
        bytesPerTexel = 8;
        break;
    case Format::Undefined:
        bytesPerTexel = 0;
        break;
    }

    std::uint64_t total = 0;
    std::uint32_t width = desc.width;
    std::uint32_t height = desc.height;
    std::uint32_t depth = desc.depth;
    for (std::uint32_t mip = 0; mip < desc.mipLevels; ++mip) {
        total += static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height) *
                 static_cast<std::uint64_t>(depth) * static_cast<std::uint64_t>(desc.arrayLayers) *
                 bytesPerTexel;
        width = std::max(1u, width >> 1u);
        height = std::max(1u, height >> 1u);
        depth = std::max(1u, depth >> 1u);
    }
    return total * static_cast<std::uint64_t>(desc.samples);
}

} // namespace

VulkanResourceManager::~VulkanResourceManager() {
    Shutdown();
}

auto VulkanResourceManager::Init(VulkanResourceManagerInitInfo info) -> Result<void> {
    Shutdown();

    device_ = info.device;
    physicalDevice_ = info.physicalDevice;
    callbacks_ = std::move(info.callbacks);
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

void VulkanResourceManager::Shutdown() noexcept {
    FlushAllRetiredObjects();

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
    retirementBuckets_.clear();
    bufferRequirementsCache_.clear();
    textureRequirementsCache_.clear();
    callbacks_ = {};
    backingBlockAlignment_ = 1;
    physicalDevice_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
}

auto VulkanResourceManager::SupportsDeviceLocalHostVisible() const noexcept -> bool {
    return gpuAllocator_.SupportsDeviceLocalHostVisible();
}

auto VulkanResourceManager::MakeBufferRequirementsCacheKey(const BufferDesc& desc,
                                                           GpuMemoryDomain domain) noexcept
    -> BufferRequirementsCacheKey {
    return BufferRequirementsCacheKey{
        .size = desc.size,
        .usage = desc.usage,
        .memoryUsage = desc.memoryUsage,
        .domain = domain,
    };
}

auto VulkanResourceManager::MakeTextureRequirementsCacheKey(const TextureDesc& desc,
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

auto VulkanResourceManager::FindCachedPlacedBufferRequirements(
    const BufferDesc& desc, GpuMemoryDomain domain) const noexcept
    -> const RhiPlacedResourceRequirements* {
    const BufferRequirementsCacheKey key = MakeBufferRequirementsCacheKey(desc, domain);
    for (const auto& entry : bufferRequirementsCache_) {
        if (entry.key.size == key.size && entry.key.usage == key.usage &&
            entry.key.memoryUsage == key.memoryUsage && entry.key.domain == key.domain) {
            return &entry.requirements;
        }
    }
    return nullptr;
}

auto VulkanResourceManager::FindCachedPlacedTextureRequirements(
    const TextureDesc& desc, GpuMemoryDomain domain) const noexcept
    -> const RhiPlacedResourceRequirements* {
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

void VulkanResourceManager::CachePlacedBufferRequirements(
    const BufferDesc& desc, GpuMemoryDomain domain,
    const RhiPlacedResourceRequirements& requirements) const {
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

void VulkanResourceManager::CachePlacedTextureRequirements(
    const TextureDesc& desc, GpuMemoryDomain domain,
    const RhiPlacedResourceRequirements& requirements) const {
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

void VulkanResourceManager::ResizeRetirementBuckets(std::uint32_t frameCount) {
    retirementBuckets_.assign(frameCount, {});
}

void VulkanResourceManager::FlushRetirementBucket(std::uint32_t slot) {
    if (slot >= retirementBuckets_.size() || retirementBuckets_[slot].empty()) {
        return;
    }

    std::vector<RetiredObject> retired = std::move(retirementBuckets_[slot]);
    retirementBuckets_[slot].clear();

    for (const auto& object : retired) {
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
    }
}

void VulkanResourceManager::FlushAllRetiredObjects() {
    for (std::uint32_t slot = 0; slot < retirementBuckets_.size(); ++slot) {
        FlushRetirementBucket(slot);
    }
}

auto VulkanResourceManager::CaptureResourceLeakReport() const -> RhiResourceLeakReport {
    RhiResourceLeakReport report;
    for (std::uint32_t index = 0; index < buffers_.size(); ++index) {
        const auto& entry = buffers_[index];
        if (!entry.inUse || entry.backingBlock.IsValid()) {
            continue;
        }
        report.committedResources.push_back(RhiLiveResourceRecord{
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
        report.committedResources.push_back(RhiLiveResourceRecord{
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
        report.backingResources.push_back(RhiLiveResourceRecord{
            .owner = "RHI/Vulkan",
            .handleKind = "BackingBlock",
            .debugName = entry.debugName,
            .bytes = entry.desc.size,
            .handleIndex = index,
            .handleGeneration = entry.generation,
            .lateDestroy = entry.releaseRequested,
        });
    }
    return report;
}

auto VulkanResourceManager::CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<BufferHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                         duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<BufferHandle>::Err(ErrorCode::DeviceLost, DeviceLostMessage("CreateBuffer"),
                                         duct::ErrorSubsystem::Rendering);
    }

    auto bufferResult = VulkanBuffer::Create(gpuAllocator_, device_, desc);
    if (bufferResult.IsErr()) {
        return Result<BufferHandle>::Err(std::move(bufferResult).TakeError());
    }
    auto buffer = std::move(bufferResult).Unwrap();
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
        buffers_[index].backingBlock = RhiBackingBlockHandle{};
        buffers_[index].inUse = true;
        buffers_[index].retiring = false;
    } else {
        index = static_cast<std::uint32_t>(buffers_.size());
        buffers_.push_back(
            {std::move(buffer), generation, desc, debugName, RhiBackingBlockHandle{}, true, false});
    }

    return Result<BufferHandle>::Ok(BufferHandle(index, generation));
}

void VulkanResourceManager::DestroyBuffer(BufferHandle handle) noexcept {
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

auto VulkanResourceManager::GetPlacedBufferRequirements(const BufferDesc& desc,
                                                        GpuMemoryDomain domain) const
    -> Result<RhiPlacedResourceRequirements> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<RhiPlacedResourceRequirements>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<RhiPlacedResourceRequirements>::Err(
            ErrorCode::DeviceLost, DeviceLostMessage("GetPlacedBufferRequirements"),
            duct::ErrorSubsystem::Rendering);
    }
    if (HasAnyFlag(desc.usage, BufferUsage::DeviceAddressable) &&
        !gpuAllocator_.SupportsBufferDeviceAddress()) {
        return Result<RhiPlacedResourceRequirements>::Err(
            ErrorCode::InvalidData,
            "Vulkan GetPlacedBufferRequirements: DeviceAddressable usage requires "
            "bufferDeviceAddress support",
            duct::ErrorSubsystem::Rendering);
    }

    auto createInfo = MakeVulkanBufferCreateInfo(desc);
    if (createInfo.IsErr()) {
        return Result<RhiPlacedResourceRequirements>::Err(std::move(createInfo).TakeError());
    }
    if (const auto* cached = FindCachedPlacedBufferRequirements(desc, domain); cached != nullptr) {
        return Result<RhiPlacedResourceRequirements>::Ok(*cached);
    }

    VkBuffer buffer = VK_NULL_HANDLE;
    const VkResult createResult = vkCreateBuffer(device_, &createInfo.Unwrap(), nullptr, &buffer);
    if (createResult != VK_SUCCESS) {
        return Result<RhiPlacedResourceRequirements>::Err(
            MakeVkError("vkCreateBuffer", createResult));
    }

    VkMemoryRequirements nativeRequirements{};
    vkGetBufferMemoryRequirements(device_, buffer, &nativeRequirements);
    vkDestroyBuffer(device_, buffer, nullptr);

    auto coherency =
        gpuAllocator_.GetMappingCoherencyForRequirements(nativeRequirements.memoryTypeBits, domain);
    if (coherency.IsErr()) {
        return Result<RhiPlacedResourceRequirements>::Err(std::move(coherency).TakeError());
    }

    RhiPlacedResourceRequirements requirements{
        .resourceKind = RhiPlacedResourceKind::Buffer,
        .requiredAllocationSize = static_cast<std::uint64_t>(nativeRequirements.size),
        .requiredAllocationAlignment = static_cast<std::uint64_t>(nativeRequirements.alignment),
        .memoryCompatibilityMask = nativeRequirements.memoryTypeBits,
        .backingBlockAlignment = (std::max)(
            static_cast<std::uint64_t>(nativeRequirements.alignment), backingBlockAlignment_),
        .domain = domain,
        .mappingCoherency = coherency.Unwrap(),
        .budgetClass = GpuMemoryBudgetClassForMemoryDomain(domain),
    };
    auto validation = Validate(requirements);
    if (validation.IsErr()) {
        return Result<RhiPlacedResourceRequirements>::Err(std::move(validation).TakeError());
    }
    CachePlacedBufferRequirements(desc, domain, requirements);
    return Result<RhiPlacedResourceRequirements>::Ok(requirements);
}

auto VulkanResourceManager::GetPlacedTextureRequirements(const TextureDesc& desc,
                                                         GpuMemoryDomain domain) const
    -> Result<RhiPlacedResourceRequirements> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<RhiPlacedResourceRequirements>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<RhiPlacedResourceRequirements>::Err(
            ErrorCode::DeviceLost, DeviceLostMessage("GetPlacedTextureRequirements"),
            duct::ErrorSubsystem::Rendering);
    }

    auto createInfo = MakeVulkanImageCreateInfo(desc);
    if (createInfo.IsErr()) {
        return Result<RhiPlacedResourceRequirements>::Err(std::move(createInfo).TakeError());
    }
    if (const auto* cached = FindCachedPlacedTextureRequirements(desc, domain); cached != nullptr) {
        return Result<RhiPlacedResourceRequirements>::Ok(*cached);
    }

    VkImage image = VK_NULL_HANDLE;
    const VkResult createResult = vkCreateImage(device_, &createInfo.Unwrap(), nullptr, &image);
    if (createResult != VK_SUCCESS) {
        return Result<RhiPlacedResourceRequirements>::Err(
            MakeVkError("vkCreateImage", createResult));
    }

    VkMemoryRequirements nativeRequirements{};
    vkGetImageMemoryRequirements(device_, image, &nativeRequirements);
    vkDestroyImage(device_, image, nullptr);

    auto coherency =
        gpuAllocator_.GetMappingCoherencyForRequirements(nativeRequirements.memoryTypeBits, domain);
    if (coherency.IsErr()) {
        return Result<RhiPlacedResourceRequirements>::Err(std::move(coherency).TakeError());
    }

    RhiPlacedResourceRequirements requirements{
        .resourceKind = RhiPlacedResourceKind::Texture,
        .requiredAllocationSize = static_cast<std::uint64_t>(nativeRequirements.size),
        .requiredAllocationAlignment = static_cast<std::uint64_t>(nativeRequirements.alignment),
        .memoryCompatibilityMask = nativeRequirements.memoryTypeBits,
        .backingBlockAlignment = (std::max)(
            static_cast<std::uint64_t>(nativeRequirements.alignment), backingBlockAlignment_),
        .domain = domain,
        .mappingCoherency = coherency.Unwrap(),
        .budgetClass = GpuMemoryBudgetClassForMemoryDomain(domain),
    };
    auto validation = Validate(requirements);
    if (validation.IsErr()) {
        return Result<RhiPlacedResourceRequirements>::Err(std::move(validation).TakeError());
    }
    CachePlacedTextureRequirements(desc, domain, requirements);
    return Result<RhiPlacedResourceRequirements>::Ok(requirements);
}

auto VulkanResourceManager::MergePlacedRequirements(
    std::span<const RhiPlacedResourceRequirements> requirements) const
    -> Result<RhiMergedBackingRequirement> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<RhiMergedBackingRequirement>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<RhiMergedBackingRequirement>::Err(
            ErrorCode::DeviceLost, DeviceLostMessage("MergePlacedRequirements"),
            duct::ErrorSubsystem::Rendering);
    }
    if (requirements.empty()) {
        return Result<RhiMergedBackingRequirement>::Err(
            ErrorCode::InvalidData, "MergePlacedRequirements: requirements must not be empty",
            duct::ErrorSubsystem::Rendering);
    }

    // Common-field compatibility: every member must share resource kind, domain, coherency and
    // budget class. Cross-kind aliasing is out of scope (D3D12 Tier-1 forbids it; Vulkan allows
    // it via mask AND but FrameGraph forms single-kind groups).
    const auto& first = requirements.front();
    auto firstValidation = Validate(first);
    if (firstValidation.IsErr()) {
        return duct::PropagateError(std::move(firstValidation).TakeError(),
                                    "MergePlacedRequirements: member[0] is invalid");
    }
    const RhiPlacedResourceKind kind = first.resourceKind;
    const GpuMemoryDomain domain = first.domain;
    const GpuMappingCoherency coherency = first.mappingCoherency;
    const GpuMemoryBudgetClass budgetClass = first.budgetClass;

    // Vulkan mask intersection: AND of all hardware memoryTypeBits. Empty intersection rejects
    // the group — per-resource `mask & mask != 0` is insufficient (the selected memory type may
    // be excluded by the intersection even when pairwise intersections are non-empty).
    std::uint32_t mergedMask = first.memoryCompatibilityMask;
    std::uint64_t mergedSize = first.requiredAllocationSize;
    std::uint64_t mergedAlignment = first.requiredAllocationAlignment;
    std::uint64_t mergedBackingAlignment = first.backingBlockAlignment;

    for (std::size_t i = 1; i < requirements.size(); ++i) {
        const auto& member = requirements[i];
        auto memberValidation = Validate(member);
        if (memberValidation.IsErr()) {
            return duct::PropagateError(std::move(memberValidation).TakeError(),
                                        "MergePlacedRequirements: member[" + std::to_string(i) +
                                            "] is invalid");
        }
        if (member.resourceKind != kind) {
            return Result<RhiMergedBackingRequirement>::Ok(RhiMergedBackingRequirement{
                .compatible = false,
                .rejectionReason = "MergePlacedRequirements: mixed resource kinds cannot share a "
                                   "backing block",
            });
        }
        if (member.domain != domain || member.mappingCoherency != coherency ||
            member.budgetClass != budgetClass) {
            return Result<RhiMergedBackingRequirement>::Ok(RhiMergedBackingRequirement{
                .compatible = false,
                .rejectionReason = "MergePlacedRequirements: domain/coherency/budget class "
                                   "mismatch",
            });
        }
        mergedMask &= member.memoryCompatibilityMask;
        mergedSize = (std::max)(mergedSize, member.requiredAllocationSize);
        mergedAlignment = (std::max)(mergedAlignment, member.requiredAllocationAlignment);
        mergedBackingAlignment = (std::max)(mergedBackingAlignment, member.backingBlockAlignment);
    }

    if (mergedMask == 0) {
        return Result<RhiMergedBackingRequirement>::Ok(RhiMergedBackingRequirement{
            .compatible = false,
            .rejectionReason = "MergePlacedRequirements: Vulkan memoryTypeBits intersection is "
                               "empty",
        });
    }

    RhiMergedBackingRequirement merged{
        .compatible = true,
        .resourceKind = kind,
        .requiredAllocationSize = mergedSize,
        .requiredAllocationAlignment = mergedAlignment,
        .memoryCompatibilityMask = mergedMask,
        .backingBlockAlignment = mergedBackingAlignment,
        .domain = domain,
        .mappingCoherency = coherency,
        .budgetClass = budgetClass,
        .memberCount = requirements.size(),
    };
    auto mergedValidation = Validate(merged);
    if (mergedValidation.IsErr()) {
        return Result<RhiMergedBackingRequirement>::Err(std::move(mergedValidation).TakeError());
    }
    return Result<RhiMergedBackingRequirement>::Ok(merged);
}

auto VulkanResourceManager::AllocateBackingBlock(const RhiBackingBlockDesc& desc)
    -> Result<RhiBackingBlockHandle> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<RhiBackingBlockHandle>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<RhiBackingBlockHandle>::Err(ErrorCode::DeviceLost,
                                                  DeviceLostMessage("AllocateBackingBlock"),
                                                  duct::ErrorSubsystem::Rendering);
    }
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<RhiBackingBlockHandle>::Err(std::move(validation).TakeError());
    }
    auto allocationResult = gpuAllocator_.AllocateBackingBlock(desc);
    if (allocationResult.IsErr()) {
        return Result<RhiBackingBlockHandle>::Err(std::move(allocationResult).TakeError());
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
    return Result<RhiBackingBlockHandle>::Ok(RhiBackingBlockHandle(index, generation));
}

void VulkanResourceManager::ReleaseBackingBlock(RhiBackingBlockHandle handle) noexcept {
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

auto VulkanResourceManager::CreatePlacedBuffer(const RhiPlacedBufferDesc& desc)
    -> Result<BufferHandle> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<BufferHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                         duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<BufferHandle>::Err(ErrorCode::DeviceLost,
                                         DeviceLostMessage("CreatePlacedBuffer"),
                                         duct::ErrorSubsystem::Rendering);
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
    auto validation = Validate(desc, backing.desc);
    if (validation.IsErr()) {
        return Result<BufferHandle>::Err(std::move(validation).TakeError());
    }
    auto requirements = GetPlacedBufferRequirements(desc.buffer, backing.desc.domain);
    if (requirements.IsErr()) {
        return Result<BufferHandle>::Err(std::move(requirements).TakeError());
    }
    auto requirementValidation = ValidatePlacedAllocationRequirements(
        desc.requiredAllocationSize, desc.requiredAllocationAlignment, desc.memoryTypeBits,
        requirements.Unwrap(), RhiPlacedResourceKind::Buffer, "CreatePlacedBuffer");
    if (requirementValidation.IsErr()) {
        return Result<BufferHandle>::Err(std::move(requirementValidation).TakeError());
    }

    auto bufferResult = VulkanBuffer::CreatePlaced(gpuAllocator_, device_, backing.allocation,
                                                   desc.offset, desc.buffer);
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

auto VulkanResourceManager::CreatePlacedTexture(const RhiPlacedTextureDesc& desc)
    -> Result<TextureHandle> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<TextureHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                          duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<TextureHandle>::Err(ErrorCode::DeviceLost,
                                          DeviceLostMessage("CreatePlacedTexture"),
                                          duct::ErrorSubsystem::Rendering);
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
    auto validation = Validate(desc, backing.desc);
    if (validation.IsErr()) {
        return Result<TextureHandle>::Err(std::move(validation).TakeError());
    }
    auto requirements = GetPlacedTextureRequirements(desc.texture, backing.desc.domain);
    if (requirements.IsErr()) {
        return Result<TextureHandle>::Err(std::move(requirements).TakeError());
    }
    auto requirementValidation = ValidatePlacedAllocationRequirements(
        desc.requiredAllocationSize, desc.requiredAllocationAlignment, desc.memoryTypeBits,
        requirements.Unwrap(), RhiPlacedResourceKind::Texture, "CreatePlacedTexture");
    if (requirementValidation.IsErr()) {
        return Result<TextureHandle>::Err(std::move(requirementValidation).TakeError());
    }

    auto textureResult = VulkanTexture::CreatePlaced(gpuAllocator_, device_, backing.allocation,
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

auto VulkanResourceManager::GetBuffer(BufferHandle handle)
    -> Result<std::reference_wrapper<VulkanBuffer>> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<std::reference_wrapper<VulkanBuffer>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid()) {
        return Result<std::reference_wrapper<VulkanBuffer>>::Err(
            ErrorCode::InvalidData, "Invalid buffer handle", duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<std::reference_wrapper<VulkanBuffer>>::Err(
            ErrorCode::DeviceLost, DeviceLostMessage("GetBuffer"), duct::ErrorSubsystem::Rendering);
    }
    if (handle.index >= buffers_.size()) {
        return Result<std::reference_wrapper<VulkanBuffer>>::Err(
            ErrorCode::InvalidData, "Buffer handle index is out of range",
            duct::ErrorSubsystem::Rendering);
    }
    auto& entry = buffers_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring ||
        !entry.buffer.IsValid()) {
        return Result<std::reference_wrapper<VulkanBuffer>>::Err(
            ErrorCode::InvalidData, "Buffer handle is stale or destroyed",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<VulkanBuffer>>::Ok(std::ref(entry.buffer));
}

auto VulkanResourceManager::GetBufferInfo(BufferHandle handle) const -> Result<BufferInfo> {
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

auto VulkanResourceManager::WriteBuffer(BufferHandle handle, std::uint64_t offset,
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
    entry.buffer.Unmap();

    return Result<void>::Ok();
}

auto VulkanResourceManager::CreateTexture(const TextureDesc& desc) -> Result<TextureHandle> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<TextureHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                          duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<TextureHandle>::Err(ErrorCode::DeviceLost, DeviceLostMessage("CreateTexture"),
                                          duct::ErrorSubsystem::Rendering);
    }

    auto textureResult = VulkanTexture::Create(gpuAllocator_, device_, desc);
    if (textureResult.IsErr()) {
        return Result<TextureHandle>::Err(std::move(textureResult).TakeError());
    }
    auto texture = std::move(textureResult).Unwrap();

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
        textures_[index].backingBlock = RhiBackingBlockHandle{};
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

void VulkanResourceManager::DestroyTexture(TextureHandle handle) noexcept {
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

auto VulkanResourceManager::GetTexture(TextureHandle handle)
    -> Result<std::reference_wrapper<VulkanTexture>> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<std::reference_wrapper<VulkanTexture>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid()) {
        return Result<std::reference_wrapper<VulkanTexture>>::Err(
            ErrorCode::InvalidData, "Invalid texture handle", duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<std::reference_wrapper<VulkanTexture>>::Err(ErrorCode::DeviceLost,
                                                                  DeviceLostMessage("GetTexture"),
                                                                  duct::ErrorSubsystem::Rendering);
    }
    if (handle.index >= textures_.size()) {
        return Result<std::reference_wrapper<VulkanTexture>>::Err(
            ErrorCode::InvalidData, "Texture handle index is out of range",
            duct::ErrorSubsystem::Rendering);
    }
    auto& entry = textures_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring ||
        !entry.texture.IsValid()) {
        return Result<std::reference_wrapper<VulkanTexture>>::Err(
            ErrorCode::InvalidData, "Texture handle is stale or destroyed",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<VulkanTexture>>::Ok(std::ref(entry.texture));
}

auto VulkanResourceManager::GetTextureInfo(TextureHandle handle) const -> Result<TextureInfo> {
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

auto VulkanResourceManager::GetTextureLayout(TextureHandle handle) const -> Result<VkImageLayout> {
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

void VulkanResourceManager::SetTextureLayout(TextureHandle handle, VkImageLayout layout) noexcept {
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

auto VulkanResourceManager::CreateSampler(const SamplerDesc& desc) -> Result<SamplerHandle> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<SamplerHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                          duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<SamplerHandle>::Err(ErrorCode::DeviceLost, DeviceLostMessage("CreateSampler"),
                                          duct::ErrorSubsystem::Rendering);
    }

    auto samplerResult = VulkanSampler::Create(physicalDevice_, device_, desc);
    if (samplerResult.IsErr()) {
        return Result<SamplerHandle>::Err(std::move(samplerResult).TakeError());
    }
    auto sampler = std::move(samplerResult).Unwrap();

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

void VulkanResourceManager::DestroySampler(SamplerHandle handle) noexcept {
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

auto VulkanResourceManager::GetSampler(SamplerHandle handle)
    -> Result<std::reference_wrapper<VulkanSampler>> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<std::reference_wrapper<VulkanSampler>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid()) {
        return Result<std::reference_wrapper<VulkanSampler>>::Err(
            ErrorCode::InvalidData, "Invalid sampler handle", duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<std::reference_wrapper<VulkanSampler>>::Err(ErrorCode::DeviceLost,
                                                                  DeviceLostMessage("GetSampler"),
                                                                  duct::ErrorSubsystem::Rendering);
    }
    if (handle.index >= samplers_.size()) {
        return Result<std::reference_wrapper<VulkanSampler>>::Err(
            ErrorCode::InvalidData, "Sampler handle index is out of range",
            duct::ErrorSubsystem::Rendering);
    }
    auto& entry = samplers_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring) {
        return Result<std::reference_wrapper<VulkanSampler>>::Err(
            ErrorCode::InvalidData, "Sampler handle is stale or destroyed",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<VulkanSampler>>::Ok(std::ref(entry.sampler));
}

auto VulkanResourceManager::ValidateCallbacks() const -> Result<void> {
    if (!callbacks_.isDeviceLost || !callbacks_.deviceLostMessage ||
        !callbacks_.canDestroyImmediately || !callbacks_.getRetirementSlot) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanResourceManager::Init: missing required callback",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto VulkanResourceManager::IsDeviceLost() const noexcept -> bool {
    return callbacks_.isDeviceLost();
}

auto VulkanResourceManager::DeviceLostMessage(const char* operation) const -> std::string {
    return callbacks_.deviceLostMessage(operation);
}

auto VulkanResourceManager::CanDestroyImmediately() const noexcept -> bool {
    return callbacks_.canDestroyImmediately();
}

auto VulkanResourceManager::GetRetirementSlot() const noexcept -> std::uint32_t {
    return callbacks_.getRetirementSlot(static_cast<std::uint32_t>(retirementBuckets_.size()));
}

void VulkanResourceManager::DestroyBufferNow(std::uint32_t index) noexcept {
    if (index >= buffers_.size()) {
        return;
    }

    auto& entry = buffers_[index];
    if (!entry.inUse && !entry.buffer.IsValid()) {
        return;
    }

    entry.buffer = VulkanBuffer{};
    entry.desc = BufferDesc{};
    entry.debugName.clear();
    ReleasePlacedBackingReference(entry.backingBlock, "DestroyBuffer");
    entry.backingBlock = RhiBackingBlockHandle{};
    entry.inUse = false;
    entry.retiring = false;
    freeBufferIndices_.push_back(index);
}

void VulkanResourceManager::DestroyTextureNow(std::uint32_t index) noexcept {
    if (index >= textures_.size()) {
        return;
    }

    auto& entry = textures_[index];
    if (!entry.inUse && !entry.texture.IsValid()) {
        return;
    }

    entry.texture = VulkanTexture{};
    entry.desc = TextureDesc{};
    entry.debugName.clear();
    ReleasePlacedBackingReference(entry.backingBlock, "DestroyTexture");
    entry.backingBlock = RhiBackingBlockHandle{};
    entry.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    entry.inUse = false;
    entry.retiring = false;
    freeTextureIndices_.push_back(index);
}

void VulkanResourceManager::DestroySamplerNow(std::uint32_t index) noexcept {
    if (index >= samplers_.size()) {
        return;
    }

    auto& entry = samplers_[index];
    if (!entry.inUse && !entry.sampler.IsValid()) {
        return;
    }

    entry.sampler = VulkanSampler{};
    entry.inUse = false;
    entry.retiring = false;
    freeSamplerIndices_.push_back(index);
}

void VulkanResourceManager::ReleaseBackingBlockNow(std::uint32_t index) noexcept {
    if (index >= backingBlocks_.size()) {
        return;
    }
    auto& entry = backingBlocks_[index];
    if (!entry.inUse || entry.livePlacedResourceCount != 0) {
        return;
    }
    gpuAllocator_.Release(entry.allocation);
    entry.desc = RhiBackingBlockDesc{};
    entry.debugName.clear();
    entry.inUse = false;
    entry.releaseRequested = false;
    ++entry.generation;
    freeBackingBlockIndices_.push_back(index);
}

void VulkanResourceManager::QueueRetiredObject(RetiredObjectKind kind, std::uint32_t index) {
    if (retirementBuckets_.empty()) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"},
                       "Resource retirement bucket list is empty while queuing a retired object");
        DUCT_ASSERT(false, "Resource retirement buckets must be initialized before deferred "
                           "resource destruction");
        switch (kind) {
        case RetiredObjectKind::Buffer:
            DestroyBufferNow(index);
            return;
        case RetiredObjectKind::Texture:
            DestroyTextureNow(index);
            return;
        case RetiredObjectKind::Sampler:
            DestroySamplerNow(index);
            return;
        }
    }

    retirementBuckets_[GetRetirementSlot()].push_back({kind, index});
}

void VulkanResourceManager::ReleasePlacedBackingReference(RhiBackingBlockHandle backingBlock,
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
