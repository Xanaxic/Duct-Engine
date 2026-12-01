#include "engine/rendering/vulkan/vk_buffer.h"

#include "engine/rendering/vulkan/vk_common.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"

#include <cstring>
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
    if (HasAnyFlag(usage, BufferUsage::AccelerationStructureBuildInput))
        flags |= VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
    if (HasAnyFlag(usage, BufferUsage::AccelerationStructureScratch))
        flags |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    if (HasAnyFlag(usage, BufferUsage::DeviceAddressable))
        flags |= VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    return flags;
}

auto MakeBufferCreateInfo(const BufferDesc& desc) -> Result<VkBufferCreateInfo> {
    DUCT_TRY(Validate(desc));

    VkBufferCreateInfo bufferInfo{};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = static_cast<VkDeviceSize>(desc.size);
    bufferInfo.usage = ConvertBufferUsage(desc.usage);
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    return Result<VkBufferCreateInfo>::Ok(bufferInfo);
}

// ── VulkanBuffer ─────────────────────────────────────────────────

Buffer::Buffer(VkDevice device, GpuAllocator* allocator, VkBuffer buffer, GpuAllocation allocation,
               VkDeviceSize size)
    : device_(device), allocator_(allocator), buffer_(buffer), allocation_(std::move(allocation)),
      size_(size), mappedPtr_(nullptr), isMappable_(allocation_.IsMappable()), mapped_(false) {}

Buffer::~Buffer() {
    Destroy();
}

Buffer::Buffer(Buffer&& other) noexcept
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

auto Buffer::operator=(Buffer&& other) noexcept -> Buffer& {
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

auto Buffer::Create(GpuAllocator& allocator, VkDevice device, const BufferDesc& desc,
                    VkBufferUsageFlags nativeUsage, std::span<const std::uint32_t> sharedFamilies,
                    bool dedicated) -> Result<Buffer> {
    if (HasAnyFlag(desc.usage, BufferUsage::DeviceAddressable) &&
        !allocator.SupportsBufferDeviceAddress()) {
        return Result<Buffer>::Err(
            ErrorCode::InvalidData,
            "VulkanBuffer: DeviceAddressable usage requires bufferDeviceAddress support",
            duct::ErrorSubsystem::Rendering);
    }

    auto bufferInfo = MakeBufferCreateInfo(desc);
    if (bufferInfo.IsErr()) {
        return Result<Buffer>::Err(std::move(bufferInfo).TakeError());
    }

    bufferInfo.Unwrap().usage |= nativeUsage;
    if (!sharedFamilies.empty()) {
        bufferInfo.Unwrap().sharingMode = VK_SHARING_MODE_CONCURRENT;
        bufferInfo.Unwrap().queueFamilyIndexCount =
            static_cast<std::uint32_t>(sharedFamilies.size());
        bufferInfo.Unwrap().pQueueFamilyIndices = sharedFamilies.data();
    }
    VkBuffer buffer = VK_NULL_HANDLE;
    DUCT_VK_CHECK_RET(vkCreateBuffer(device, &bufferInfo.Unwrap(), nullptr, &buffer), Buffer);

    // 3. Allocate and bind memory through the backend allocator boundary.
    auto allocationResult =
        allocator.AllocateForBuffer(buffer,
                                    {
                                        .size = static_cast<VkDeviceSize>(desc.size),
                                        .domain = DomainForMemoryUsage(desc.memoryUsage),
                                        .resourceKind = GpuAllocationResourceKind::Buffer,
                                        .debugName = desc.debugName,
                                        .budgetClass = dedicated ? GpuMemoryBudgetClass::Transient
                                                                 : GpuMemoryBudgetClass::Default,
                                    },
                                    dedicated);
    if (allocationResult.IsErr()) {
        vkDestroyBuffer(device, buffer, nullptr);
        return Result<Buffer>::Err(std::move(allocationResult).TakeError());
    }
    auto allocation = std::move(allocationResult).Unwrap();

    auto bindResult = allocator.BindBufferMemory(allocation, buffer);
    if (bindResult.IsErr()) {
        allocator.Release(allocation);
        vkDestroyBuffer(device, buffer, nullptr);
        return Result<Buffer>::Err(std::move(bindResult).TakeError());
    }

    // 4. Debug naming (best-effort)
    if (desc.debugName) {
        SetDebugObjectName(device, VK_OBJECT_TYPE_BUFFER, reinterpret_cast<std::uint64_t>(buffer),
                           desc.debugName);
    }

    DUCT_LOG_VERBOSE(log::Category{"Vulkan"}, "Buffer created: size=%llu, mappable=%d, name=%s",
                     static_cast<unsigned long long>(desc.size), allocation.IsMappable() ? 1 : 0,
                     desc.debugName ? desc.debugName : "(unnamed)");

    Buffer result(device, &allocator, buffer, std::move(allocation),
                  static_cast<VkDeviceSize>(desc.size));
    if (desc.persistentHostWrite) {
        auto mapped = result.Map();
        if (mapped.IsErr()) {
            return Result<Buffer>::Err(std::move(mapped).TakeError());
        }
    }
    return Result<Buffer>::Ok(std::move(result));
}

auto Buffer::CreatePlaced(GpuAllocator& allocator, VkDevice device,
                          GpuAllocation& backingAllocation, VkDeviceSize offset,
                          const BufferDesc& desc) -> Result<Buffer> {
    DUCT_TRY(Validate(desc));
    if (HasAnyFlag(desc.usage, BufferUsage::DeviceAddressable) &&
        !allocator.SupportsBufferDeviceAddress()) {
        return Result<Buffer>::Err(
            ErrorCode::InvalidData,
            "VulkanBuffer: DeviceAddressable usage requires bufferDeviceAddress support",
            duct::ErrorSubsystem::Rendering);
    }

    auto bufferInfo = MakeBufferCreateInfo(desc);
    if (bufferInfo.IsErr()) {
        return Result<Buffer>::Err(std::move(bufferInfo).TakeError());
    }

    auto bufferResult =
        allocator.CreateAliasingBuffer(backingAllocation, offset, bufferInfo.Unwrap());
    if (bufferResult.IsErr()) {
        return Result<Buffer>::Err(std::move(bufferResult).TakeError());
    }
    VkBuffer buffer = bufferResult.Unwrap();
    if (desc.debugName) {
        SetDebugObjectName(device, VK_OBJECT_TYPE_BUFFER, reinterpret_cast<std::uint64_t>(buffer),
                           desc.debugName);
    }

    return Result<Buffer>::Ok(
        Buffer(device, &allocator, buffer, GpuAllocation{}, static_cast<VkDeviceSize>(desc.size)));
}

// ── Map / Unmap ──────────────────────────────────────────────────

auto Buffer::Map() -> Result<void*> {
    if (!isMappable_) {
        return Result<void*>::Err(ErrorCode::InvalidData, "Cannot map non-host-visible buffer",
                                  duct::ErrorSubsystem::Rendering);
    }
    if (mapped_) {
        return Result<void*>::Ok(mappedPtr_);
    }

    auto mapResult = allocator_->Map(allocation_);
    if (mapResult.IsErr()) {
        return Result<void*>::Err(std::move(mapResult).TakeError());
    }
    mappedPtr_ = mapResult.Unwrap();
    mapped_ = true;
    return Result<void*>::Ok(mappedPtr_);
}

auto Buffer::Read(std::uint64_t offset, std::span<std::byte> data) -> Result<void> {
    if (data.empty() || offset > size_ || data.size() > size_ - offset)
        return Result<void>::Err(ErrorCode::InvalidData, "Readback range exceeds buffer",
                                 ErrorSubsystem::Rendering);
    DUCT_TRY_ASSIGN(auto mapped, Map());
    auto invalidated = allocator_->Invalidate(allocation_, offset, data.size());
    if (invalidated.IsErr()) {
        Unmap();
        return invalidated;
    }
    std::memcpy(data.data(), static_cast<const std::byte*>(mapped) + offset, data.size());
    Unmap();
    return Result<void>::Ok();
}

void Buffer::Unmap() noexcept {
    if (mapped_ && device_ != VK_NULL_HANDLE && allocation_.IsValid()) {
        allocator_->Unmap(allocation_);
        mappedPtr_ = nullptr;
        mapped_ = false;
    }
}

// ── Destroy ──────────────────────────────────────────────────────

void Buffer::Destroy() noexcept {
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
