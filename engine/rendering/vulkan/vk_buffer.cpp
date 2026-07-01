#include "vk_buffer.h"

#include "vk_common.h"

#include "engine/core/log/log.h"

#include <vulkan/vulkan.h>

#include <string>

namespace duct::rhi::vulkan {

// ── Helpers ──────────────────────────────────────────────────────

// Convert RHI BufferUsage flags to Vulkan VkBufferUsageFlags.
[[nodiscard]] static VkBufferUsageFlags ConvertBufferUsage(BufferUsage usage) noexcept {
    VkBufferUsageFlags flags = 0;
    if (HasAnyFlag(usage, BufferUsage::Vertex))
        flags |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    if (HasAnyFlag(usage, BufferUsage::Index))
        flags |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    if (HasAnyFlag(usage, BufferUsage::Uniform))
        flags |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    if (HasAnyFlag(usage, BufferUsage::Storage))
        flags |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    if (HasAnyFlag(usage, BufferUsage::Indirect))
        flags |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    if (HasAnyFlag(usage, BufferUsage::TransferSrc))
        flags |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (HasAnyFlag(usage, BufferUsage::TransferDst))
        flags |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (HasAnyFlag(usage, BufferUsage::DeviceAddressable))
        flags |= VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    return flags;
}

auto MakeVulkanBufferCreateInfo(const BufferDesc& desc) -> Result<VkBufferCreateInfo> {
    auto validateResult = Validate(desc);
    if (validateResult.IsErr()) {
        return Result<VkBufferCreateInfo>::Err(validateResult.GetError(),
                                               std::string(validateResult.GetMessage()));
    }

    VkBufferCreateInfo bufferInfo{};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = static_cast<VkDeviceSize>(desc.size);
    bufferInfo.usage = ConvertBufferUsage(desc.usage);
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    return Result<VkBufferCreateInfo>::Ok(bufferInfo);
}

// ── VulkanBuffer ─────────────────────────────────────────────────

VulkanBuffer::VulkanBuffer(VkDevice device, VulkanGpuAllocator* allocator, VkBuffer buffer,
                           VulkanGpuAllocation allocation, VkDeviceSize size)
    : device_(device), allocator_(allocator), buffer_(buffer), allocation_(std::move(allocation)),
      size_(size), mappedPtr_(nullptr), isMappable_(allocation_.IsMappable()), mapped_(false) {}

VulkanBuffer::~VulkanBuffer() {
    Destroy();
}

VulkanBuffer::VulkanBuffer(VulkanBuffer&& other) noexcept
    : device_(other.device_), allocator_(other.allocator_), buffer_(other.buffer_),
      allocation_(std::move(other.allocation_)), size_(other.size_), mappedPtr_(other.mappedPtr_),
      isMappable_(other.isMappable_), mapped_(other.mapped_) {
    other.device_ = VK_NULL_HANDLE;
    other.allocator_ = nullptr;
    other.buffer_ = VK_NULL_HANDLE;
    other.size_ = 0;
    other.mappedPtr_ = nullptr;
    other.isMappable_ = false;
    other.mapped_ = false;
}

auto VulkanBuffer::operator=(VulkanBuffer&& other) noexcept -> VulkanBuffer& {
    if (this != &other) {
        Destroy();
        device_ = other.device_;
        allocator_ = other.allocator_;
        buffer_ = other.buffer_;
        allocation_ = std::move(other.allocation_);
        size_ = other.size_;
        mappedPtr_ = other.mappedPtr_;
        isMappable_ = other.isMappable_;
        mapped_ = other.mapped_;
        other.device_ = VK_NULL_HANDLE;
        other.allocator_ = nullptr;
        other.buffer_ = VK_NULL_HANDLE;
        other.size_ = 0;
        other.mappedPtr_ = nullptr;
        other.isMappable_ = false;
        other.mapped_ = false;
    }
    return *this;
}

// ── Create ───────────────────────────────────────────────────────

auto VulkanBuffer::Create(VulkanGpuAllocator& allocator, VkDevice device, const BufferDesc& desc)
    -> Result<VulkanBuffer> {
    if (HasAnyFlag(desc.usage, BufferUsage::DeviceAddressable) &&
        !allocator.SupportsBufferDeviceAddress()) {
        return Result<VulkanBuffer>::Err(
            ErrorCode::InvalidData,
            "VulkanBuffer: DeviceAddressable usage requires bufferDeviceAddress support");
    }

    auto bufferInfo = MakeVulkanBufferCreateInfo(desc);
    if (bufferInfo.IsErr()) {
        return Result<VulkanBuffer>::Err(bufferInfo.GetError(),
                                         std::string(bufferInfo.GetMessage()));
    }

    VkBuffer buffer = VK_NULL_HANDLE;
    DUCT_VK_CHECK_RET(vkCreateBuffer(device, &bufferInfo.Unwrap(), nullptr, &buffer), VulkanBuffer);

    // 3. Allocate and bind memory through the backend allocator boundary.
    auto allocationResult = allocator.AllocateForBuffer(
        buffer, {
                    .size = static_cast<VkDeviceSize>(desc.size),
                    .domain = DomainForMemoryUsage(desc.memoryUsage),
                    .resourceKind = VulkanGpuAllocationResourceKind::Buffer,
                    .debugName = desc.debugName,
                    .budgetClass = GpuMemoryBudgetClass::Default,
                });
    if (allocationResult.IsErr()) {
        vkDestroyBuffer(device, buffer, nullptr);
        return Result<VulkanBuffer>::Err(allocationResult.GetError(),
                                         std::string(allocationResult.GetMessage()));
    }
    auto allocation = std::move(allocationResult).Unwrap();

    auto bindResult = allocator.BindBufferMemory(allocation, buffer);
    if (bindResult.IsErr()) {
        allocator.Release(allocation);
        vkDestroyBuffer(device, buffer, nullptr);
        return Result<VulkanBuffer>::Err(bindResult.GetError(),
                                         std::string(bindResult.GetMessage()));
    }

    // 4. Debug naming (best-effort)
    if (desc.debugName) {
        SetDebugObjectName(device, VK_OBJECT_TYPE_BUFFER, reinterpret_cast<std::uint64_t>(buffer),
                           desc.debugName);
    }

    DUCT_LOG_DEBUG(log::Category{"Vulkan"}, "Buffer created: size=%llu, mappable=%d, name=%s",
                   static_cast<unsigned long long>(desc.size), allocation.IsMappable() ? 1 : 0,
                   desc.debugName ? desc.debugName : "(unnamed)");

    return Result<VulkanBuffer>::Ok(VulkanBuffer(device, &allocator, buffer, std::move(allocation),
                                                 static_cast<VkDeviceSize>(desc.size)));
}

auto VulkanBuffer::CreatePlaced(VulkanGpuAllocator& allocator, VkDevice device,
                                VulkanGpuAllocation& backingAllocation, VkDeviceSize offset,
                                const BufferDesc& desc) -> Result<VulkanBuffer> {
    auto validateResult = Validate(desc);
    if (validateResult.IsErr()) {
        return Result<VulkanBuffer>::Err(validateResult.GetError(),
                                         std::string(validateResult.GetMessage()));
    }
    if (HasAnyFlag(desc.usage, BufferUsage::DeviceAddressable) &&
        !allocator.SupportsBufferDeviceAddress()) {
        return Result<VulkanBuffer>::Err(
            ErrorCode::InvalidData,
            "VulkanBuffer: DeviceAddressable usage requires bufferDeviceAddress support");
    }

    auto bufferInfo = MakeVulkanBufferCreateInfo(desc);
    if (bufferInfo.IsErr()) {
        return Result<VulkanBuffer>::Err(bufferInfo.GetError(),
                                         std::string(bufferInfo.GetMessage()));
    }

    auto bufferResult =
        allocator.CreateAliasingBuffer(backingAllocation, offset, bufferInfo.Unwrap());
    if (bufferResult.IsErr()) {
        return Result<VulkanBuffer>::Err(bufferResult.GetError(),
                                         std::string(bufferResult.GetMessage()));
    }
    VkBuffer buffer = bufferResult.Unwrap();
    if (desc.debugName) {
        SetDebugObjectName(device, VK_OBJECT_TYPE_BUFFER, reinterpret_cast<std::uint64_t>(buffer),
                           desc.debugName);
    }

    return Result<VulkanBuffer>::Ok(VulkanBuffer(device, &allocator, buffer, VulkanGpuAllocation{},
                                                 static_cast<VkDeviceSize>(desc.size)));
}

// ── Map / Unmap ──────────────────────────────────────────────────

auto VulkanBuffer::Map() -> Result<void*> {
    if (!isMappable_) {
        return Result<void*>::Err(ErrorCode::InvalidData, "Cannot map non-host-visible buffer");
    }
    if (mapped_) {
        return Result<void*>::Ok(mappedPtr_);
    }

    auto mapResult = allocator_->Map(allocation_);
    if (mapResult.IsErr()) {
        return Result<void*>::Err(mapResult.GetError(), std::string(mapResult.GetMessage()));
    }
    mappedPtr_ = mapResult.Unwrap();
    mapped_ = true;
    return Result<void*>::Ok(mappedPtr_);
}

void VulkanBuffer::Unmap() noexcept {
    if (mapped_ && device_ != VK_NULL_HANDLE && allocation_.IsValid()) {
        allocator_->Unmap(allocation_);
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
    if (allocation_.IsValid() && allocator_ != nullptr) {
        allocator_->Release(allocation_);
    }
    device_ = VK_NULL_HANDLE;
    allocator_ = nullptr;
    buffer_ = VK_NULL_HANDLE;
    size_ = 0;
    mappedPtr_ = nullptr;
    isMappable_ = false;
    mapped_ = false;
}

} // namespace duct::rhi::vulkan
