#include "vk_gpu_allocator.h"

#include "engine/core/error/assert.h"
#include "engine/core/log/log.h"

#include "vk_common.h"

#include <string>
#include <utility>

namespace duct::rhi::vulkan {

namespace {

[[nodiscard]] auto DomainIndex(VulkanGpuAllocationDomain domain) noexcept -> std::size_t {
    return static_cast<std::size_t>(domain);
}

[[nodiscard]] auto DefaultAllocatorCallbacks() noexcept -> VulkanGpuAllocatorCallbacks {
    return VulkanGpuAllocatorCallbacks{
        .getPhysicalDeviceMemoryProperties = &vkGetPhysicalDeviceMemoryProperties,
        .allocateMemory = &vkAllocateMemory,
        .freeMemory = &vkFreeMemory,
    };
}

[[nodiscard]] auto NormalizeCallbacks(VulkanGpuAllocatorCallbacks callbacks) noexcept
    -> VulkanGpuAllocatorCallbacks {
    const auto defaults = DefaultAllocatorCallbacks();
    if (callbacks.getPhysicalDeviceMemoryProperties == nullptr) {
        callbacks.getPhysicalDeviceMemoryProperties = defaults.getPhysicalDeviceMemoryProperties;
    }
    if (callbacks.allocateMemory == nullptr) {
        callbacks.allocateMemory = defaults.allocateMemory;
    }
    if (callbacks.freeMemory == nullptr) {
        callbacks.freeMemory = defaults.freeMemory;
    }
    return callbacks;
}

[[nodiscard]] auto BuildAllocationContext(const VulkanGpuAllocationCreateInfo& createInfo)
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
                                                 const VulkanGpuAllocationCreateInfo& createInfo)
    -> std::string {
    return BuildVkErrorMessage(operation, result) + " for " + BuildAllocationContext(createInfo);
}

} // namespace

auto ToString(VulkanGpuAllocationDomain domain) noexcept -> const char* {
    switch (domain) {
    case VulkanGpuAllocationDomain::DeviceLocal:
        return "DeviceLocal";
    case VulkanGpuAllocationDomain::Upload:
        return "Upload";
    case VulkanGpuAllocationDomain::Readback:
        return "Readback";
    case VulkanGpuAllocationDomain::TransientFrame:
        return "TransientFrame";
    case VulkanGpuAllocationDomain::BackendPrivate:
        return "BackendPrivate";
    case VulkanGpuAllocationDomain::Count:
        break;
    }
    return "Unknown";
}

auto ToString(VulkanGpuAllocationResourceKind kind) noexcept -> const char* {
    switch (kind) {
    case VulkanGpuAllocationResourceKind::Buffer:
        return "Buffer";
    case VulkanGpuAllocationResourceKind::Texture:
        return "Texture";
    case VulkanGpuAllocationResourceKind::BackendPrivate:
        return "BackendPrivate";
    }
    return "Unknown";
}

auto DomainForMemoryUsage(MemoryUsage usage) noexcept -> VulkanGpuAllocationDomain {
    switch (usage) {
    case MemoryUsage::GpuOnly:
        return VulkanGpuAllocationDomain::DeviceLocal;
    case MemoryUsage::CpuToGpu:
        return VulkanGpuAllocationDomain::Upload;
    case MemoryUsage::GpuToCpu:
        return VulkanGpuAllocationDomain::Readback;
    }
    return VulkanGpuAllocationDomain::DeviceLocal;
}

auto MemoryPropertyFlagsForDomain(VulkanGpuAllocationDomain domain) noexcept
    -> VkMemoryPropertyFlags {
    switch (domain) {
    case VulkanGpuAllocationDomain::DeviceLocal:
    case VulkanGpuAllocationDomain::TransientFrame:
    case VulkanGpuAllocationDomain::BackendPrivate:
        return VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    case VulkanGpuAllocationDomain::Upload:
    case VulkanGpuAllocationDomain::Readback:
        return VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    case VulkanGpuAllocationDomain::Count:
        break;
    }
    return 0;
}

auto IsMappableDomain(VulkanGpuAllocationDomain domain) noexcept -> bool {
    switch (domain) {
    case VulkanGpuAllocationDomain::Upload:
    case VulkanGpuAllocationDomain::Readback:
        return true;
    case VulkanGpuAllocationDomain::DeviceLocal:
    case VulkanGpuAllocationDomain::TransientFrame:
    case VulkanGpuAllocationDomain::BackendPrivate:
    case VulkanGpuAllocationDomain::Count:
        return false;
    }
    return false;
}

auto SelectVulkanMemoryType(const VkPhysicalDeviceMemoryProperties& properties,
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
                                      "VulkanGpuAllocator: no compatible memory type");
}

void VulkanGpuAllocatorStats::RecordAllocation(VulkanGpuAllocationDomain domain,
                                               VkDeviceSize size) noexcept {
    if (domain == VulkanGpuAllocationDomain::Count) {
        return;
    }
    ++liveAllocationCount;
    liveBytes += size;
    liveBytesByDomain[DomainIndex(domain)] += size;
}

void VulkanGpuAllocatorStats::RecordRelease(VulkanGpuAllocationDomain domain,
                                            VkDeviceSize size) noexcept {
    if (domain == VulkanGpuAllocationDomain::Count) {
        return;
    }
    if (liveAllocationCount > 0) {
        --liveAllocationCount;
    }
    liveBytes = liveBytes >= size ? liveBytes - size : 0;
    auto& domainBytes = liveBytesByDomain[DomainIndex(domain)];
    domainBytes = domainBytes >= size ? domainBytes - size : 0;
}

auto VulkanGpuAllocatorStats::LiveBytesForDomain(VulkanGpuAllocationDomain domain) const noexcept
    -> VkDeviceSize {
    if (domain == VulkanGpuAllocationDomain::Count) {
        return 0;
    }
    return liveBytesByDomain[DomainIndex(domain)];
}

VulkanGpuAllocation::VulkanGpuAllocation(VkDeviceMemory memory, VkDeviceSize size,
                                         std::uint32_t memoryTypeIndex,
                                         VulkanGpuAllocationDomain domain,
                                         VulkanGpuAllocationResourceKind resourceKind,
                                         std::string debugName, std::uint64_t creationSerial,
                                         bool mappable)
    : memory_(memory), size_(size), memoryTypeIndex_(memoryTypeIndex), domain_(domain),
      resourceKind_(resourceKind), debugName_(std::move(debugName)),
      creationSerial_(creationSerial), mappable_(mappable) {}

VulkanGpuAllocation::VulkanGpuAllocation(VulkanGpuAllocation&& other) noexcept
    : memory_(other.memory_), size_(other.size_), memoryTypeIndex_(other.memoryTypeIndex_),
      domain_(other.domain_), resourceKind_(other.resourceKind_),
      debugName_(std::move(other.debugName_)), creationSerial_(other.creationSerial_),
      mappable_(other.mappable_) {
    other.ResetNoFree();
}

auto VulkanGpuAllocation::operator=(VulkanGpuAllocation&& other) noexcept -> VulkanGpuAllocation& {
    if (this != &other) {
        DUCT_ASSERT(!IsValid(),
                    "VulkanGpuAllocation must be released before move assignment overwrites it");
        memory_ = other.memory_;
        size_ = other.size_;
        memoryTypeIndex_ = other.memoryTypeIndex_;
        domain_ = other.domain_;
        resourceKind_ = other.resourceKind_;
        debugName_ = std::move(other.debugName_);
        creationSerial_ = other.creationSerial_;
        mappable_ = other.mappable_;
        other.ResetNoFree();
    }
    return *this;
}

void VulkanGpuAllocation::ResetNoFree() noexcept {
    memory_ = VK_NULL_HANDLE;
    size_ = 0;
    memoryTypeIndex_ = 0;
    domain_ = VulkanGpuAllocationDomain::DeviceLocal;
    resourceKind_ = VulkanGpuAllocationResourceKind::Buffer;
    debugName_.clear();
    creationSerial_ = 0;
    mappable_ = false;
}

VulkanGpuAllocator::VulkanGpuAllocator(VkPhysicalDevice physicalDevice, VkDevice device) noexcept {
    Init(physicalDevice, device);
}

void VulkanGpuAllocator::Init(VkPhysicalDevice physicalDevice, VkDevice device,
                              VulkanGpuAllocatorCallbacks callbacks) noexcept {
    if (stats_.liveAllocationCount != 0) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"},
                       "VulkanGpuAllocator::Init rejected with %u live allocations",
                       stats_.liveAllocationCount);
        return;
    }
    physicalDevice_ = physicalDevice;
    device_ = device;
    callbacks_ = NormalizeCallbacks(callbacks);
    stats_ = {};
    nextCreationSerial_ = 1;
}

auto VulkanGpuAllocator::Reset() -> Result<void> {
    if (stats_.liveAllocationCount != 0) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"},
                       "VulkanGpuAllocator::Reset rejected with %u live allocations (%llu bytes)",
                       stats_.liveAllocationCount,
                       static_cast<unsigned long long>(stats_.liveBytes));
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "VulkanGpuAllocator::Reset requires all allocations to be released first");
    }
    physicalDevice_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
    callbacks_ = {};
    stats_ = {};
    nextCreationSerial_ = 1;
    return Result<void>::Ok();
}

auto VulkanGpuAllocator::Allocate(const VulkanGpuAllocationCreateInfo& createInfo)
    -> Result<VulkanGpuAllocation> {
    if (physicalDevice_ == VK_NULL_HANDLE || device_ == VK_NULL_HANDLE) {
        return Result<VulkanGpuAllocation>::Err(ErrorCode::InvalidData,
                                                "VulkanGpuAllocator: allocator not initialized");
    }
    if (createInfo.size == 0) {
        return Result<VulkanGpuAllocation>::Err(ErrorCode::InvalidData,
                                                "VulkanGpuAllocator: cannot allocate zero-sized " +
                                                    BuildAllocationContext(createInfo));
    }
    if (createInfo.memoryTypeBits == 0) {
        return Result<VulkanGpuAllocation>::Err(ErrorCode::OutOfGPUMemory,
                                                "VulkanGpuAllocator: memoryTypeBits is zero for " +
                                                    BuildAllocationContext(createInfo));
    }

    VkPhysicalDeviceMemoryProperties memoryProperties{};
    callbacks_.getPhysicalDeviceMemoryProperties(physicalDevice_, &memoryProperties);

    const auto requiredProperties = MemoryPropertyFlagsForDomain(createInfo.domain);
    auto memoryTypeResult =
        SelectVulkanMemoryType(memoryProperties, createInfo.memoryTypeBits, requiredProperties);
    if (memoryTypeResult.IsErr()) {
        return Result<VulkanGpuAllocation>::Err(
            memoryTypeResult.GetError(),
            std::string(memoryTypeResult.GetMessage()) + " for " +
                BuildAllocationContext(createInfo) +
                ", memoryTypeBits=" + std::to_string(createInfo.memoryTypeBits));
    }

    const auto memoryTypeIndex = memoryTypeResult.Unwrap();
    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = createInfo.size;
    allocInfo.memoryTypeIndex = memoryTypeIndex;

    VkDeviceMemory memory = VK_NULL_HANDLE;
    const VkResult allocResult = callbacks_.allocateMemory(device_, &allocInfo, nullptr, &memory);
    if (allocResult != VK_SUCCESS) {
        return Result<VulkanGpuAllocation>::Err(
            VkResultToErrorCode(allocResult),
            BuildAllocationFailureMessage("vkAllocateMemory", allocResult, createInfo));
    }

    if (createInfo.debugName != nullptr) {
        SetDebugObjectName(device_, VK_OBJECT_TYPE_DEVICE_MEMORY,
                           reinterpret_cast<std::uint64_t>(memory), createInfo.debugName);
    }

    const bool mappable = (memoryProperties.memoryTypes[memoryTypeIndex].propertyFlags &
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0;
    const std::uint64_t creationSerial = nextCreationSerial_++;
    stats_.RecordAllocation(createInfo.domain, createInfo.size);

    return Result<VulkanGpuAllocation>::Ok(VulkanGpuAllocation(
        memory, createInfo.size, memoryTypeIndex, createInfo.domain, createInfo.resourceKind,
        createInfo.debugName != nullptr ? createInfo.debugName : "", creationSerial, mappable));
}

void VulkanGpuAllocator::Release(VulkanGpuAllocation& allocation) noexcept {
    if (!allocation.IsValid()) {
        return;
    }
    if (device_ == VK_NULL_HANDLE) {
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
    callbacks_.freeMemory(device_, allocation.memory_, nullptr);
    stats_.RecordRelease(allocation.domain_, allocation.size_);
    allocation.ResetNoFree();
}

} // namespace duct::rhi::vulkan
