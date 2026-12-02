#include "engine/rendering/vulkan/vk_gpu_allocator.h"

#include "engine/core/error/assert.h"
#include "engine/core/log/log.h"

#include "engine/core/error/result_macros.h"
#include "engine/rendering/vulkan/vk_common.h"

#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include <algorithm>
#include <string>
#include <utility>

namespace duct::rhi::vulkan {

namespace {

[[nodiscard]] auto DomainIndex(GpuAllocationDomain domain) noexcept -> std::size_t {
    return static_cast<std::size_t>(domain);
}

[[nodiscard]] auto BuildAllocationContext(const GpuAllocationCreateInfo& createInfo)
    -> std::string {
    std::string message = std::string(ToString(createInfo.resourceKind)) + " allocation: size=" +
                          std::to_string(static_cast<unsigned long long>(createInfo.size)) +
                          ", domain=" + ToString(createInfo.domain);
    if (createInfo.debugName != nullptr) {
        message += ", name='";
        message += createInfo.debugName;
        message += "'";
    }
    return message;
}

[[nodiscard]] auto BuildAllocationFailureMessage(const char* operation, VkResult result,
                                                 const GpuAllocationCreateInfo& createInfo)
    -> std::string {
    return BuildVkErrorMessage(operation, result) + " for " + BuildAllocationContext(createInfo);
}

[[nodiscard]] auto MakeVmaAllocationCreateInfo(const GpuAllocationCreateInfo& createInfo) noexcept
    -> VmaAllocationCreateInfo {
    const auto policy = BuildGpuAllocationPolicy(createInfo.domain);
    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_UNKNOWN;
    allocInfo.requiredFlags = policy.requiredFlags;
    allocInfo.preferredFlags = policy.preferredFlags;
    allocInfo.memoryTypeBits = createInfo.memoryTypeBits;
    if (createInfo.domain == GpuAllocationDomain::Upload) {
        allocInfo.flags |= VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
    } else if (policy.mappable) {
        allocInfo.flags |= VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT;
    }
    return allocInfo;
}

[[nodiscard]] auto IsPreferredPlacement(VkMemoryPropertyFlags actual,
                                        VkMemoryPropertyFlags preferred) noexcept -> bool {
    return preferred == 0 || (actual & preferred) == preferred;
}

[[nodiscard]] auto
HasDeviceLocalHostVisibleMemoryType(const VkPhysicalDeviceMemoryProperties& properties) noexcept
    -> bool {
    constexpr VkMemoryPropertyFlags kRequired =
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
        if ((properties.memoryTypes[i].propertyFlags & kRequired) == kRequired) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto BudgetHeapDomains(const VkPhysicalDeviceMemoryProperties& properties) noexcept
    -> std::array<GpuMemoryDomain, VK_MAX_MEMORY_HEAPS> {
    std::array<bool, VK_MAX_MEMORY_HEAPS> deviceOnly{};
    bool hasDeviceOnlyHeap = false;
    constexpr auto local = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    constexpr auto visible = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
        const auto& type = properties.memoryTypes[i];
        if ((properties.memoryHeaps[type.heapIndex].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) &&
            (type.propertyFlags & (local | visible)) == local) {
            deviceOnly[type.heapIndex] = true;
            hasDeviceOnlyHeap = true;
        }
    }

    std::array<GpuMemoryDomain, VK_MAX_MEMORY_HEAPS> domains;
    domains.fill(GpuMemoryDomain::BackendPrivate);
    for (std::uint32_t i = 0; i < properties.memoryHeapCount; ++i) {
        if (properties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
            // A dedicated BAR heap must not constrain VRAM. On UMA or fully host-visible
            // VRAM, the host-visible local heap itself is the device's local budget.
            domains[i] = hasDeviceOnlyHeap && !deviceOnly[i]
                             ? GpuMemoryDomain::DeviceLocalHostVisible
                             : GpuMemoryDomain::DeviceLocal;
        }
    }
    return domains;
}

} // namespace

auto MemoryPropertyFlagsForDomain(GpuAllocationDomain domain) noexcept -> VkMemoryPropertyFlags {
    return BuildGpuAllocationPolicy(domain).requiredFlags != 0
               ? BuildGpuAllocationPolicy(domain).requiredFlags
               : BuildGpuAllocationPolicy(domain).preferredFlags;
}

auto IsMappableDomain(GpuAllocationDomain domain) noexcept -> bool {
    return BuildGpuAllocationPolicy(domain).mappable;
}

auto MappingCoherencyForMemoryProperties(VkMemoryPropertyFlags properties,
                                         GpuMemoryDomain domain) noexcept -> GpuMappingCoherency {
    if ((properties & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) == 0) {
        return GpuMappingCoherency::NonMappable;
    }
    if ((properties & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0) {
        return GpuMappingCoherency::PersistentMapped;
    }
    return domain == GpuMemoryDomain::Readback ? GpuMappingCoherency::ExplicitInvalidateRequired
                                               : GpuMappingCoherency::ExplicitFlushRequired;
}

auto BuildGpuAllocationPolicy(GpuAllocationDomain domain) noexcept -> GpuAllocationPolicy {
    switch (domain) {
    case GpuAllocationDomain::DeviceLocal:
    case GpuAllocationDomain::TransientFrame:
    case GpuAllocationDomain::BackendPrivate:
        return GpuAllocationPolicy{
            .requiredFlags = 0,
            .preferredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
            .mappable = false,
        };
    case GpuAllocationDomain::DeviceLocalHostVisible:
        return GpuAllocationPolicy{
            .requiredFlags =
                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT,
            .preferredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            .mappable = true,
        };
    case GpuAllocationDomain::Upload:
        return GpuAllocationPolicy{
            .requiredFlags =
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            .preferredFlags = 0,
            .mappable = true,
        };
    case GpuAllocationDomain::Readback:
        return GpuAllocationPolicy{
            .requiredFlags =
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            .preferredFlags = VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
            .mappable = true,
        };
    case GpuAllocationDomain::Count:
        break;
    }
    return {};
}

auto SelectMemoryType(const VkPhysicalDeviceMemoryProperties& properties,
                      std::uint32_t memoryTypeBits, VkMemoryPropertyFlags requiredProperties)
    -> Result<std::uint32_t> {
    for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
        const bool bitsMatch = (memoryTypeBits & (1u << i)) != 0;
        const bool propsMatch =
            (properties.memoryTypes[i].propertyFlags & requiredProperties) == requiredProperties;
        if (bitsMatch && propsMatch) {
            return Result<std::uint32_t>::Ok(i);
        }
    }

    return Result<std::uint32_t>::Err(ErrorCode::OutOfGPUMemory,
                                      "VulkanGpuAllocator: no compatible memory type",
                                      duct::ErrorSubsystem::Rendering);
}

void GpuAllocatorStats::RecordAllocation(GpuAllocationDomain domain, VkDeviceSize size) noexcept {
    if (domain == GpuAllocationDomain::Count) {
        return;
    }
    ++liveAllocationCount;
    liveBytes += size;
    liveBytesByDomain[DomainIndex(domain)] += size;
}

void GpuAllocatorStats::RecordRelease(GpuAllocationDomain domain, VkDeviceSize size) noexcept {
    if (domain == GpuAllocationDomain::Count) {
        return;
    }
    if (liveAllocationCount > 0) {
        --liveAllocationCount;
    }
    liveBytes = liveBytes >= size ? liveBytes - size : 0;
    auto& domainBytes = liveBytesByDomain[DomainIndex(domain)];
    domainBytes = domainBytes >= size ? domainBytes - size : 0;
}

void GpuAllocatorStats::RecordNonPreferredHeapPlacement(GpuAllocationDomain domain,
                                                        GpuAllocationResourceKind resourceKind,
                                                        const char* debugName, VkDeviceSize size) {
    ++nonPreferredHeapPlacementCount;
    placementDiagnostics.push_back(GpuPressureDiagnostic{
        .kind = GpuPressureDiagnosticKind::NonPreferredHeapPlacement,
        .severity = GpuDiagnosticSeverity::Warning,
        .pressureLevel = GpuMemoryPressureLevel::Warning,
        .owner = "RHI/Vulkan",
        .handleKind = ToString(resourceKind),
        .debugName = debugName == nullptr ? std::string{} : std::string(debugName),
        .message = std::string("non-preferred heap placement for ") + ToString(domain),
        .bytes = size,
    });
}

auto GpuAllocatorStats::CapturePlacementDiagnostics() const -> std::vector<GpuPressureDiagnostic> {
    return placementDiagnostics;
}

auto GpuAllocatorStats::LiveBytesForDomain(GpuAllocationDomain domain) const noexcept
    -> VkDeviceSize {
    if (domain == GpuAllocationDomain::Count) {
        return 0;
    }
    return liveBytesByDomain[DomainIndex(domain)];
}

GpuAllocation::GpuAllocation(VmaAllocation allocation, VkDeviceMemory memory, VkDeviceSize size,
                             std::uint32_t memoryTypeIndex, GpuAllocationDomain domain,
                             GpuAllocationResourceKind resourceKind, std::string debugName,
                             std::uint64_t creationSerial, GpuMemoryBudgetClass budgetClass,
                             bool mappable)
    : allocation_(allocation), memory_(memory), size_(size), memoryTypeIndex_(memoryTypeIndex),
      domain_(domain), resourceKind_(resourceKind), debugName_(std::move(debugName)),
      creationSerial_(creationSerial), budgetClass_(budgetClass), mappable_(mappable) {}

GpuAllocation::GpuAllocation(GpuAllocation&& other) noexcept
    : allocation_(other.allocation_), memory_(other.memory_), size_(other.size_),
      memoryTypeIndex_(other.memoryTypeIndex_), domain_(other.domain_),
      resourceKind_(other.resourceKind_), debugName_(std::move(other.debugName_)),
      creationSerial_(other.creationSerial_), budgetClass_(other.budgetClass_),
      mappable_(other.mappable_) {
    other.ResetNoFree();
}

auto GpuAllocation::operator=(GpuAllocation&& other) noexcept -> GpuAllocation& {
    if (this != &other) {
        DUCT_ASSERT(!IsValid(),
                    "VulkanGpuAllocation must be released before move assignment overwrites it");
        allocation_ = other.allocation_;
        memory_ = other.memory_;
        size_ = other.size_;
        memoryTypeIndex_ = other.memoryTypeIndex_;
        domain_ = other.domain_;
        resourceKind_ = other.resourceKind_;
        debugName_ = std::move(other.debugName_);
        creationSerial_ = other.creationSerial_;
        budgetClass_ = other.budgetClass_;
        mappable_ = other.mappable_;
        other.ResetNoFree();
    }
    return *this;
}

void GpuAllocation::ResetNoFree() noexcept {
    allocation_ = nullptr;
    memory_ = VK_NULL_HANDLE;
    size_ = 0;
    memoryTypeIndex_ = 0;
    domain_ = GpuAllocationDomain::DeviceLocal;
    resourceKind_ = GpuAllocationResourceKind::Buffer;
    debugName_.clear();
    creationSerial_ = 0;
    budgetClass_ = GpuMemoryBudgetClass::Default;
    mappable_ = false;
}

auto GpuAllocator::Init(const GpuAllocatorInitInfo& initInfo) noexcept -> Result<void> {
    if (stats_.liveAllocationCount != 0) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"},
                       "VulkanGpuAllocator::Init rejected with %u live allocations",
                       stats_.liveAllocationCount);
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "VulkanGpuAllocator::Init requires all allocations to be released first",
            duct::ErrorSubsystem::Rendering);
    }
    if (allocator_ != nullptr) {
        vmaDestroyAllocator(allocator_);
        allocator_ = nullptr;
    }

    physicalDevice_ = initInfo.physicalDevice;
    device_ = initInfo.device;
    stats_ = {};
    nextCreationSerial_ = 1;
    supportsMemoryBudget_ = initInfo.enableMemoryBudget;
    supportsBufferDeviceAddress_ = initInfo.enableBufferDeviceAddress;
    supportsDeviceLocalHostVisible_ = false;
    memoryProperties_ = {};

    if (initInfo.instance == VK_NULL_HANDLE || physicalDevice_ == VK_NULL_HANDLE ||
        device_ == VK_NULL_HANDLE) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"},
                       "VulkanGpuAllocator::Init requires instance, physical device and device");
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "VulkanGpuAllocator::Init requires instance, physical device and device",
            duct::ErrorSubsystem::Rendering);
    }

    vkGetPhysicalDeviceMemoryProperties(physicalDevice_, &memoryProperties_);
    supportsDeviceLocalHostVisible_ = HasDeviceLocalHostVisibleMemoryType(memoryProperties_);

    VmaAllocatorCreateInfo allocatorInfo{};
    allocatorInfo.flags = 0;
    if (supportsMemoryBudget_) {
        allocatorInfo.flags |= VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT;
    }
    if (supportsBufferDeviceAddress_) {
        allocatorInfo.flags |= VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
    }
    allocatorInfo.physicalDevice = physicalDevice_;
    allocatorInfo.device = device_;
    allocatorInfo.instance = initInfo.instance;
    allocatorInfo.vulkanApiVersion = initInfo.vulkanApiVersion;

    const VkResult createResult = vmaCreateAllocator(&allocatorInfo, &allocator_);
    if (createResult != VK_SUCCESS) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"}, "%s",
                       BuildVkErrorMessage("vmaCreateAllocator", createResult).c_str());
        allocator_ = nullptr;
        return Result<void>::Err(ErrorCode::OutOfMemory,
                                 BuildVkErrorMessage("vmaCreateAllocator", createResult),
                                 duct::ErrorSubsystem::Rendering);
    }

    if (!supportsMemoryBudget_) {
        DUCT_LOG_WARN(log::Category{"Vulkan"},
                      "VK_EXT_memory_budget is unavailable; VulkanGpuAllocator budget sampling "
                      "will report an explicit unsupported diagnostic");
    }
    if (!supportsDeviceLocalHostVisible_) {
        DUCT_LOG_INFO(log::Category{"Vulkan"},
                      "No device-local host-visible Vulkan memory type detected; UMA/ReBAR "
                      "direct-write paths remain unsupported on this adapter");
    }

    return Result<void>::Ok();
}

auto GpuAllocator::Reset() -> Result<void> {
    if (stats_.liveAllocationCount != 0) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"},
                       "VulkanGpuAllocator::Reset rejected with %u live allocations (%llu bytes)",
                       stats_.liveAllocationCount,
                       static_cast<unsigned long long>(stats_.liveBytes));
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "VulkanGpuAllocator::Reset requires all allocations to be released first",
            duct::ErrorSubsystem::Rendering);
    }
    if (allocator_ != nullptr) {
        vmaDestroyAllocator(allocator_);
        allocator_ = nullptr;
    }
    physicalDevice_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
    memoryProperties_ = {};
    stats_ = {};
    nextCreationSerial_ = 1;
    supportsDeviceLocalHostVisible_ = false;
    supportsBufferDeviceAddress_ = false;
    supportsMemoryBudget_ = false;
    return Result<void>::Ok();
}

auto GpuAllocator::Allocate(const VkMemoryRequirements& requirements,
                            const GpuAllocationCreateInfo& createInfo, VkBuffer dedicatedBuffer,
                            VkImage dedicatedImage) -> Result<GpuAllocation> {
    if (allocator_ == nullptr) {
        return Result<GpuAllocation>::Err(ErrorCode::NotInitialized,
                                          "VulkanGpuAllocator: allocator not initialized",
                                          duct::ErrorSubsystem::Rendering);
    }
    if (requirements.size == 0) {
        return Result<GpuAllocation>::Err(ErrorCode::InvalidData,
                                          "VulkanGpuAllocator: cannot allocate zero-sized " +
                                              BuildAllocationContext(createInfo),
                                          duct::ErrorSubsystem::Rendering);
    }
    if (createInfo.domain == GpuAllocationDomain::DeviceLocalHostVisible &&
        !supportsDeviceLocalHostVisible_) {
        return Result<GpuAllocation>::Err(
            ErrorCode::InvalidData,
            "VulkanGpuAllocator: DeviceLocalHostVisible requested but no UMA/ReBAR compatible "
            "device-local host-visible heap is available",
            duct::ErrorSubsystem::Rendering);
    }

    GpuAllocationCreateInfo resolvedInfo = createInfo;
    resolvedInfo.size = requirements.size;
    resolvedInfo.memoryTypeBits = requirements.memoryTypeBits;
    VmaAllocationCreateInfo allocInfo = MakeVmaAllocationCreateInfo(resolvedInfo);

    VmaAllocation allocation = nullptr;
    VmaAllocationInfo allocationInfo{};
    VkResult result;
    if (dedicatedBuffer != VK_NULL_HANDLE) {
        allocInfo.flags |= VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
        result = vmaAllocateMemoryForBuffer(allocator_, dedicatedBuffer, &allocInfo, &allocation,
                                            &allocationInfo);
    } else if (dedicatedImage != VK_NULL_HANDLE) {
        allocInfo.flags |= VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
        result = vmaAllocateMemoryForImage(allocator_, dedicatedImage, &allocInfo, &allocation,
                                           &allocationInfo);
    } else {
        result =
            vmaAllocateMemory(allocator_, &requirements, &allocInfo, &allocation, &allocationInfo);
    }
    if (result != VK_SUCCESS) {
        return Result<GpuAllocation>::Err(
            VkResultToErrorCode(result),
            BuildAllocationFailureMessage("vmaAllocateMemory", result, resolvedInfo),
            duct::ErrorSubsystem::Rendering);
    }

    if (resolvedInfo.debugName != nullptr) {
        vmaSetAllocationName(allocator_, allocation, resolvedInfo.debugName);
    }

    const auto memoryTypeIndex = allocationInfo.memoryType;
    const VkMemoryPropertyFlags actualProperties =
        memoryProperties_.memoryTypes[memoryTypeIndex].propertyFlags;
    const auto policy = BuildGpuAllocationPolicy(resolvedInfo.domain);
    if (!IsPreferredPlacement(actualProperties, policy.preferredFlags)) {
        stats_.RecordNonPreferredHeapPlacement(resolvedInfo.domain, resolvedInfo.resourceKind,
                                               resolvedInfo.debugName, allocationInfo.size);
        DUCT_LOG_WARN(log::Category{"Vulkan"},
                      "VMA placed %s in a non-preferred heap: memoryType=%u properties=0x%x "
                      "preferred=0x%x name=%s",
                      ToString(resolvedInfo.resourceKind), memoryTypeIndex, actualProperties,
                      policy.preferredFlags,
                      resolvedInfo.debugName != nullptr ? resolvedInfo.debugName : "(unnamed)");
    }

    const bool mappable = (actualProperties & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0;
    const std::uint64_t creationSerial = nextCreationSerial_++;
    stats_.RecordAllocation(resolvedInfo.domain, allocationInfo.size);

    return Result<GpuAllocation>::Ok(
        GpuAllocation(allocation, allocationInfo.deviceMemory, allocationInfo.size, memoryTypeIndex,
                      resolvedInfo.domain, resolvedInfo.resourceKind,
                      resolvedInfo.debugName != nullptr ? resolvedInfo.debugName : "",
                      creationSerial, resolvedInfo.budgetClass, mappable));
}

auto GpuAllocator::GetCompatibleMemoryTypes(std::uint32_t memoryTypeBits,
                                            GpuMemoryDomain domain) const noexcept
    -> std::uint32_t {
    const auto required = BuildGpuAllocationPolicy(DomainForGpuMemoryDomain(domain)).requiredFlags;
    std::uint32_t compatible = 0;
    for (std::uint32_t i = 0; i < memoryProperties_.memoryTypeCount; ++i) {
        if ((memoryProperties_.memoryTypes[i].propertyFlags & required) == required)
            compatible |= 1u << i;
    }
    return memoryTypeBits & compatible;
}

auto GpuAllocator::GetMappingCoherencyForRequirements(std::uint32_t memoryTypeBits,
                                                      GpuMemoryDomain domain) const
    -> Result<GpuMappingCoherency> {
    if (allocator_ == nullptr) {
        return Result<GpuMappingCoherency>::Err(
            ErrorCode::InvalidData,
            "VulkanGpuAllocator: mapping coherency query requires initialized allocator",
            duct::ErrorSubsystem::Rendering);
    }

    const auto allocationDomain = DomainForGpuMemoryDomain(domain);
    const auto policy = BuildGpuAllocationPolicy(allocationDomain);
    if (!policy.mappable) {
        return Result<GpuMappingCoherency>::Ok(GpuMappingCoherency::NonMappable);
    }
    if (memoryTypeBits == 0) {
        return Result<GpuMappingCoherency>::Err(
            ErrorCode::InvalidData,
            "VulkanGpuAllocator: mapping coherency query requires non-zero memory type bits",
            duct::ErrorSubsystem::Rendering);
    }
    if (allocationDomain == GpuAllocationDomain::DeviceLocalHostVisible &&
        !supportsDeviceLocalHostVisible_) {
        return Result<GpuMappingCoherency>::Err(
            ErrorCode::InvalidData,
            "VulkanGpuAllocator: DeviceLocalHostVisible requested but no compatible memory type is "
            "available",
            duct::ErrorSubsystem::Rendering);
    }

    bool foundCompatibleType = false;
    bool mayUseNonCoherentMemory = false;
    memoryTypeBits = GetCompatibleMemoryTypes(memoryTypeBits, domain);
    for (std::uint32_t i = 0; i < memoryProperties_.memoryTypeCount; ++i) {
        if ((memoryTypeBits & (1u << i)) == 0) {
            continue;
        }
        const VkMemoryPropertyFlags properties = memoryProperties_.memoryTypes[i].propertyFlags;
        foundCompatibleType = true;
        if ((properties & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) == 0) {
            mayUseNonCoherentMemory = true;
        }
    }
    if (!foundCompatibleType) {
        return Result<GpuMappingCoherency>::Err(
            ErrorCode::OutOfGPUMemory,
            "VulkanGpuAllocator: no compatible memory type for mapping coherency query",
            duct::ErrorSubsystem::Rendering);
    }

    const VkMemoryPropertyFlags representativeProperties =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
        (mayUseNonCoherentMemory ? 0 : VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    return Result<GpuMappingCoherency>::Ok(
        MappingCoherencyForMemoryProperties(representativeProperties, domain));
}

auto GpuAllocator::AllocateForBuffer(VkBuffer buffer, const GpuAllocationCreateInfo& createInfo,
                                     bool dedicated) -> Result<GpuAllocation> {
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(device_, buffer, &requirements);
    return Allocate(requirements, createInfo, dedicated ? buffer : VK_NULL_HANDLE, VK_NULL_HANDLE);
}

auto GpuAllocator::AllocateForImage(VkImage image, const GpuAllocationCreateInfo& createInfo,
                                    bool dedicated) -> Result<GpuAllocation> {
    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device_, image, &requirements);
    return Allocate(requirements, createInfo, VK_NULL_HANDLE, dedicated ? image : VK_NULL_HANDLE);
}

auto GpuAllocator::AllocateBackingBlock(const BackingBlockDesc& desc) -> Result<GpuAllocation> {
    DUCT_TRY(Validate(desc));

    VkMemoryRequirements requirements{};
    requirements.size = desc.size;
    requirements.alignment = desc.alignment;
    requirements.memoryTypeBits = desc.memoryTypeBits;

    return Allocate(requirements, GpuAllocationCreateInfo{
                                      .size = static_cast<VkDeviceSize>(desc.size),
                                      .memoryTypeBits = requirements.memoryTypeBits,
                                      .domain = DomainForGpuMemoryDomain(desc.domain),
                                      .resourceKind = GpuAllocationResourceKind::BackendPrivate,
                                      .debugName = desc.debugName,
                                      .budgetClass = desc.budgetClass,
                                  });
}

void GpuAllocator::Release(GpuAllocation& allocation) noexcept {
    if (!allocation.IsValid()) {
        return;
    }
    if (allocator_ == nullptr) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"},
                       "VulkanGpuAllocator::Release rejected valid allocation after allocator "
                       "device was reset: serial=%llu size=%llu name=%s",
                       static_cast<unsigned long long>(allocation.creationSerial_),
                       static_cast<unsigned long long>(allocation.size_),
                       allocation.debugName_.empty() ? "(unnamed)" : allocation.debugName_.c_str());
        DUCT_ASSERT(false,
                    "VulkanGpuAllocator::Release called with a valid allocation after Reset");
        return;
    }
    vmaFreeMemory(allocator_, allocation.allocation_);
    stats_.RecordRelease(allocation.domain_, allocation.size_);
    allocation.ResetNoFree();
}

auto GpuAllocator::BindBufferMemory(GpuAllocation& allocation, VkBuffer buffer) -> Result<void> {
    if (allocator_ == nullptr || !allocation.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanGpuAllocator::BindBufferMemory requires a valid allocation",
                                 duct::ErrorSubsystem::Rendering);
    }
    const VkResult result = vmaBindBufferMemory(allocator_, allocation.GetVmaAllocation(), buffer);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(MakeVkError("vmaBindBufferMemory", result));
    }
    return Result<void>::Ok();
}

auto GpuAllocator::BindImageMemory(GpuAllocation& allocation, VkImage image) -> Result<void> {
    if (allocator_ == nullptr || !allocation.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanGpuAllocator::BindImageMemory requires a valid allocation",
                                 duct::ErrorSubsystem::Rendering);
    }
    const VkResult result = vmaBindImageMemory(allocator_, allocation.GetVmaAllocation(), image);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(MakeVkError("vmaBindImageMemory", result));
    }
    return Result<void>::Ok();
}

auto GpuAllocator::Map(GpuAllocation& allocation) -> Result<void*> {
    if (allocator_ == nullptr || !allocation.IsValid()) {
        return Result<void*>::Err(ErrorCode::InvalidData,
                                  "VulkanGpuAllocator::Map requires a valid allocation",
                                  duct::ErrorSubsystem::Rendering);
    }
    if (!allocation.IsMappable()) {
        return Result<void*>::Err(ErrorCode::InvalidData, "Cannot map non-host-visible allocation",
                                  duct::ErrorSubsystem::Rendering);
    }
    void* data = nullptr;
    const VkResult result = vmaMapMemory(allocator_, allocation.GetVmaAllocation(), &data);
    if (result != VK_SUCCESS) {
        return Result<void*>::Err(MakeVkError("vmaMapMemory", result));
    }
    return Result<void*>::Ok(data);
}

auto GpuAllocator::Invalidate(GpuAllocation& allocation, VkDeviceSize offset, VkDeviceSize size)
    -> Result<void> {
    if (allocator_ == nullptr || !allocation.IsValid() || !allocation.IsMappable() ||
        offset > allocation.GetSize() || size > allocation.GetSize() - offset)
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Vulkan readback invalidation requires a valid host-visible range",
                                 ErrorSubsystem::Rendering);
    const auto result =
        vmaInvalidateAllocation(allocator_, allocation.GetVmaAllocation(), offset, size);
    if (result != VK_SUCCESS)
        return Result<void>::Err(MakeVkError("vmaInvalidateAllocation", result));
    return Result<void>::Ok();
}

void GpuAllocator::Unmap(GpuAllocation& allocation) noexcept {
    if (allocator_ != nullptr && allocation.IsValid()) {
        vmaUnmapMemory(allocator_, allocation.GetVmaAllocation());
    }
}

auto GpuAllocator::CreateAliasingBuffer(GpuAllocation& allocation, VkDeviceSize offset,
                                        const VkBufferCreateInfo& bufferInfo) -> Result<VkBuffer> {
    if (allocator_ == nullptr || !allocation.IsValid()) {
        return Result<VkBuffer>::Err(ErrorCode::InvalidData,
                                     "CreateAliasingBuffer requires a valid backing allocation",
                                     duct::ErrorSubsystem::Rendering);
    }
    VkBuffer buffer = VK_NULL_HANDLE;
    const VkResult result = vmaCreateAliasingBuffer2(allocator_, allocation.GetVmaAllocation(),
                                                     offset, &bufferInfo, &buffer);
    if (result != VK_SUCCESS) {
        return Result<VkBuffer>::Err(MakeVkError("vmaCreateAliasingBuffer2", result));
    }
    return Result<VkBuffer>::Ok(buffer);
}

auto GpuAllocator::CreateAliasingImage(GpuAllocation& allocation, VkDeviceSize offset,
                                       const VkImageCreateInfo& imageInfo) -> Result<VkImage> {
    if (allocator_ == nullptr || !allocation.IsValid()) {
        return Result<VkImage>::Err(ErrorCode::InvalidData,
                                    "CreateAliasingImage requires a valid backing allocation",
                                    duct::ErrorSubsystem::Rendering);
    }
    VkImage image = VK_NULL_HANDLE;
    const VkResult result = vmaCreateAliasingImage2(allocator_, allocation.GetVmaAllocation(),
                                                    offset, &imageInfo, &image);
    if (result != VK_SUCCESS) {
        return Result<VkImage>::Err(MakeVkError("vmaCreateAliasingImage2", result));
    }
    return Result<VkImage>::Ok(image);
}

auto GpuAllocator::NativeBackingCapacity(const GpuAllocation& allocation) const noexcept
    -> VkDeviceSize {
    VmaAllocationInfo2 info{};
    vmaGetAllocationInfo2(allocator_, allocation.GetVmaAllocation(), &info);
    return info.blockSize;
}

auto GpuAllocator::SampleBudget() const -> GpuBudgetSnapshot {
    GpuBudgetSnapshot snapshot{};
    snapshot.heapCount = memoryProperties_.memoryHeapCount;
    if (allocator_ == nullptr || physicalDevice_ == VK_NULL_HANDLE) {
        snapshot.diagnostic =
            "VulkanGpuAllocator budget sampling requires an initialized allocator";
        return snapshot;
    }
    if (!supportsMemoryBudget_) {
        snapshot.diagnostic =
            "VK_EXT_memory_budget unavailable; Vulkan heap budget values are unsupported";
        return snapshot;
    }

    VkPhysicalDeviceMemoryBudgetPropertiesEXT budgets{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 properties{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, .pNext = &budgets};
    vkGetPhysicalDeviceMemoryProperties2(physicalDevice_, &properties);
    const auto domains = BudgetHeapDomains(memoryProperties_);
    const std::uint32_t heapCount =
        std::min<std::uint32_t>(memoryProperties_.memoryHeapCount, VK_MAX_MEMORY_HEAPS);
    for (std::uint32_t i = 0; i < heapCount; ++i) {
        snapshot.heapUsage[i] = budgets.heapUsage[i];
        snapshot.heapBudget[i] = budgets.heapBudget[i];
        snapshot.supported |=
            snapshot.heapBudget[i] != 0 && domains[i] == GpuMemoryDomain::DeviceLocal;
    }
    if (!snapshot.supported)
        snapshot.diagnostic = "VK_EXT_memory_budget returned no usable device-local budget";
    return snapshot;
}

auto GpuAllocator::CaptureMemoryBudget() const -> GpuMemoryBudgetSnapshot {
    return BuildMemoryBudgetSnapshot(SampleBudget(), memoryProperties_);
}

auto BuildMemoryBudgetSnapshot(const GpuBudgetSnapshot& budget,
                               const VkPhysicalDeviceMemoryProperties& memoryProperties)
    -> GpuMemoryBudgetSnapshot {
    if (!budget.supported) {
        return MakeUnsupportedMemoryBudgetSnapshot(
            "Vulkan", budget.diagnostic.empty()
                          ? "VK_EXT_memory_budget heap budget sampling is unavailable"
                          : budget.diagnostic);
    }

    GpuMemoryBudgetSnapshot snapshot;
    const std::uint32_t heapCount =
        std::min<std::uint32_t>(budget.heapCount, memoryProperties.memoryHeapCount);
    const auto domains = BudgetHeapDomains(memoryProperties);
    snapshot.heaps.reserve(heapCount);
    for (std::uint32_t index = 0; index < heapCount; ++index) {
        const auto domain = domains[index];
        const bool system = domain == GpuMemoryDomain::BackendPrivate;
        // A non-device-local heap is system memory shared by upload/readback allocations rather
        // than one public allocation domain, so it is reported as a backend-private bucket.
        snapshot.heaps.push_back(GpuMemoryHeapBudget{
            .domain = domain,
            .budgetClass =
                system ? GpuMemoryBudgetClass::BackendPrivate : GpuMemoryBudgetClass::Default,
            .usageBytes = budget.heapUsage[index],
            .budgetBytes = budget.heapBudget[index],
            .budgetSupported = budget.heapBudget[index] != 0,
            .debugName = "Vulkan heap " + std::to_string(index) +
                         (system ? " (system)"
                          : domain == GpuMemoryDomain::DeviceLocalHostVisible
                              ? " (device-local host-visible)"
                              : " (device-local)"),
        });
    }
    FinalizeBudgetSnapshot(snapshot);
    return snapshot;
}

} // namespace duct::rhi::vulkan
