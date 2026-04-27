#include "vk_buffer.h"

#include "vk_common.h"

#include "engine/core/log/log.h"

#include <vulkan/vulkan.h>

#include <string>

namespace duct {
namespace rhi {
namespace vulkan {

// ── Helpers ──────────────────────────────────────────────────────

// Convert RHI BufferUsage flags to Vulkan VkBufferUsageFlags.
[[nodiscard]] static VkBufferUsageFlags ConvertBufferUsage(BufferUsage usage) noexcept {
    VkBufferUsageFlags flags = 0;
    if (HasAnyFlag(usage, BufferUsage::Vertex))      flags |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    if (HasAnyFlag(usage, BufferUsage::Index))       flags |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    if (HasAnyFlag(usage, BufferUsage::Uniform))     flags |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    if (HasAnyFlag(usage, BufferUsage::Storage))     flags |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    if (HasAnyFlag(usage, BufferUsage::Indirect))    flags |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    if (HasAnyFlag(usage, BufferUsage::TransferSrc)) flags |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (HasAnyFlag(usage, BufferUsage::TransferDst)) flags |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    return flags;
}

// Find a memory type index that supports memoryTypeBits AND has ALL requiredProperties.
[[nodiscard]] static auto FindMemoryType(VkPhysicalDevice physicalDevice,
                                         std::uint32_t memoryTypeBits,
                                         VkMemoryPropertyFlags requiredProperties)
    -> Result<std::uint32_t> {

    VkPhysicalDeviceMemoryProperties memProperties{};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memProperties);

    for (std::uint32_t i = 0; i < memProperties.memoryTypeCount; ++i) {
        const bool bitsMatch = (memoryTypeBits & (1u << i)) != 0;
        const bool propsMatch =
            (memProperties.memoryTypes[i].propertyFlags & requiredProperties) == requiredProperties;
        if (bitsMatch && propsMatch) {
            return Result<std::uint32_t>::Ok(i);
        }
    }

    return Result<std::uint32_t>::Err(
        ErrorCode::OutOfGPUMemory,
        "Failed to find suitable memory type");
}

// Best-effort debug object naming via VK_EXT_debug_utils.
static void SetDebugObjectName(VkDevice device,
                               VkObjectType objectType,
                               std::uint64_t objectHandle,
                               const char* name) noexcept {
    if (!name || !device || objectHandle == 0) return;

    auto func = reinterpret_cast<PFN_vkSetDebugUtilsObjectNameEXT>(
        vkGetDeviceProcAddr(device, "vkSetDebugUtilsObjectNameEXT"));
    if (!func) return;

    VkDebugUtilsObjectNameInfoEXT nameInfo{};
    nameInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
    nameInfo.objectType = objectType;
    nameInfo.objectHandle = objectHandle;
    nameInfo.pObjectName = name;
    func(device, &nameInfo);
}

// ── VulkanBuffer ─────────────────────────────────────────────────

VulkanBuffer::VulkanBuffer(VkDevice device,
                           VkBuffer buffer,
                           VkDeviceMemory memory,
                           VkDeviceSize size,
                           bool isMappable)
    : device_(device)
    , buffer_(buffer)
    , memory_(memory)
    , size_(size)
    , mappedPtr_(nullptr)
    , isMappable_(isMappable)
    , mapped_(false) {}

VulkanBuffer::~VulkanBuffer() {
    Destroy();
}

VulkanBuffer::VulkanBuffer(VulkanBuffer&& other) noexcept
    : device_(other.device_)
    , buffer_(other.buffer_)
    , memory_(other.memory_)
    , size_(other.size_)
    , mappedPtr_(other.mappedPtr_)
    , isMappable_(other.isMappable_)
    , mapped_(other.mapped_) {
    other.device_ = VK_NULL_HANDLE;
    other.buffer_ = VK_NULL_HANDLE;
    other.memory_ = VK_NULL_HANDLE;
    other.size_ = 0;
    other.mappedPtr_ = nullptr;
    other.isMappable_ = false;
    other.mapped_ = false;
}

auto VulkanBuffer::operator=(VulkanBuffer&& other) noexcept -> VulkanBuffer& {
    if (this != &other) {
        Destroy();
        device_ = other.device_;
        buffer_ = other.buffer_;
        memory_ = other.memory_;
        size_ = other.size_;
        mappedPtr_ = other.mappedPtr_;
        isMappable_ = other.isMappable_;
        mapped_ = other.mapped_;
        other.device_ = VK_NULL_HANDLE;
        other.buffer_ = VK_NULL_HANDLE;
        other.memory_ = VK_NULL_HANDLE;
        other.size_ = 0;
        other.mappedPtr_ = nullptr;
        other.isMappable_ = false;
        other.mapped_ = false;
    }
    return *this;
}

// ── Create ───────────────────────────────────────────────────────

auto VulkanBuffer::Create(VkPhysicalDevice physicalDevice,
                          VkDevice device,
                          const BufferDesc& desc) -> Result<VulkanBuffer> {
    // 1. Validate descriptor
    auto validateResult = Validate(desc);
    if (validateResult.IsErr()) {
        return Result<VulkanBuffer>::Err(
            validateResult.GetError(),
            std::string(validateResult.GetMessage()));
    }

    // 2. Create VkBuffer
    VkBufferCreateInfo bufferInfo{};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = static_cast<VkDeviceSize>(desc.size);
    bufferInfo.usage = ConvertBufferUsage(desc.usage);
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VkBuffer buffer = VK_NULL_HANDLE;
    DUCT_VK_CHECK_RET(vkCreateBuffer(device, &bufferInfo, nullptr, &buffer),
                      VulkanBuffer);

    // 3. Query memory requirements
    VkMemoryRequirements memReqs{};
    vkGetBufferMemoryRequirements(device, buffer, &memReqs);

    // 4. Determine memory property flags
    VkMemoryPropertyFlags memoryPropertyFlags = 0;
    bool requestMappable = false;
    switch (desc.memoryUsage) {
        case MemoryUsage::GpuOnly:
            memoryPropertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
            break;
        case MemoryUsage::CpuToGpu:
            memoryPropertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                  VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            requestMappable = true;
            break;
        case MemoryUsage::GpuToCpu:
            memoryPropertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                  VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            requestMappable = true;
            break;
    }

    // 5. Find suitable memory type
    auto memTypeResult = FindMemoryType(
        physicalDevice, memReqs.memoryTypeBits, memoryPropertyFlags);
    if (memTypeResult.IsErr()) {
        vkDestroyBuffer(device, buffer, nullptr);
        return Result<VulkanBuffer>::Err(
            memTypeResult.GetError(),
            std::string(memTypeResult.GetMessage()));
    }

    // 6. Allocate memory
    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReqs.size;
    allocInfo.memoryTypeIndex = memTypeResult.Unwrap();

    VkDeviceMemory memory = VK_NULL_HANDLE;
    {
        const VkResult allocResult = vkAllocateMemory(device, &allocInfo, nullptr, &memory);
        if (allocResult != VK_SUCCESS) {
            vkDestroyBuffer(device, buffer, nullptr);
            return Result<VulkanBuffer>::Err(
                VkResultToErrorCode(allocResult),
                BuildVkErrorMessage("vkAllocateMemory", allocResult));
        }
    }

    // 7. Bind buffer to memory
    {
        const VkResult bindResult = vkBindBufferMemory(device, buffer, memory, 0);
        if (bindResult != VK_SUCCESS) {
            vkFreeMemory(device, memory, nullptr);
            vkDestroyBuffer(device, buffer, nullptr);
            return Result<VulkanBuffer>::Err(
                VkResultToErrorCode(bindResult),
                BuildVkErrorMessage("vkBindBufferMemory", bindResult));
        }
    }

    // 8. Determine if actually mappable (requested AND host-visible)
    bool isMappable = false;
    if (requestMappable) {
        VkPhysicalDeviceMemoryProperties physMemProps{};
        vkGetPhysicalDeviceMemoryProperties(physicalDevice, &physMemProps);
        const auto typeIndex = allocInfo.memoryTypeIndex;
        if (typeIndex < physMemProps.memoryTypeCount) {
            isMappable = (physMemProps.memoryTypes[typeIndex].propertyFlags &
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0;
        }
    }

    // 9. Debug naming (best-effort)
    if (desc.debugName) {
        SetDebugObjectName(device, VK_OBJECT_TYPE_BUFFER,
                           reinterpret_cast<std::uint64_t>(buffer),
                           desc.debugName);
    }

    DUCT_LOG_DEBUG(log::Category{"Vulkan"},
        "Buffer created: size=%llu, mappable=%d, name=%s",
        static_cast<unsigned long long>(desc.size),
        isMappable ? 1 : 0,
        desc.debugName ? desc.debugName : "(unnamed)");

    return Result<VulkanBuffer>::Ok(
        VulkanBuffer(device, buffer, memory, static_cast<VkDeviceSize>(desc.size), isMappable));
}

// ── Map / Unmap ──────────────────────────────────────────────────

auto VulkanBuffer::Map() -> Result<void*> {
    if (!isMappable_) {
        return Result<void*>::Err(
            ErrorCode::InvalidData,
            "Cannot map non-host-visible buffer");
    }
    if (mapped_) {
        return Result<void*>::Ok(mappedPtr_);
    }

    void* pData = nullptr;
    const VkResult result = vkMapMemory(device_, memory_, 0, size_, 0, &pData);
    if (result != VK_SUCCESS) {
        return Result<void*>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkMapMemory", result));
    }
    mappedPtr_ = pData;
    mapped_ = true;
    return Result<void*>::Ok(pData);
}

void VulkanBuffer::Unmap() noexcept {
    if (mapped_ && device_ != VK_NULL_HANDLE && memory_ != VK_NULL_HANDLE) {
        vkUnmapMemory(device_, memory_);
        mappedPtr_ = nullptr;
        mapped_ = false;
    }
}

// ── Destroy ──────────────────────────────────────────────────────

void VulkanBuffer::Destroy() noexcept {
    if (mapped_) {
        Unmap();
    }
    if (buffer_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkDestroyBuffer(device_, buffer_, nullptr);
    }
    if (memory_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkFreeMemory(device_, memory_, nullptr);
    }
    device_ = VK_NULL_HANDLE;
    buffer_ = VK_NULL_HANDLE;
    memory_ = VK_NULL_HANDLE;
    size_ = 0;
    mappedPtr_ = nullptr;
    isMappable_ = false;
    mapped_ = false;
}

} // namespace vulkan
} // namespace rhi
} // namespace duct
