#include "linear_allocator.h"

#include "engine/core/error/assert.h"

#include <algorithm>
#include <cstdint>

namespace duct::memory {

LinearAllocator::LinearAllocator(std::size_t capacityBytes)
    : capacityBytes_(capacityBytes), storage_(std::make_unique<std::byte[]>(capacityBytes_)) {
    DUCT_ASSERT(capacityBytes_ > sizeof(kGuardPattern), "LinearAllocator capacity too small");
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: size/alignment are distinct allocation parameters; swapping them would produce misaligned memory
void* LinearAllocator::Allocate(std::size_t size, std::size_t alignment,
                                const char* /*debugName*/) {
    DUCT_ASSERT(alignment != 0 && (alignment & (alignment - 1U)) == 0,
                "alignment must be power of two");

    const std::size_t alignedOffset = AlignUp(offsetBytes_, alignment);
    const std::size_t required = alignedOffset + size + sizeof(kGuardPattern);

    if (required > capacityBytes_) {
        Fatal("LinearAllocator", "Frame allocator exhausted");
    }

    std::byte* allocation = storage_.get() + alignedOffset;
    auto* guard = reinterpret_cast<std::uint32_t*>(allocation + size);
    *guard = kGuardPattern;

    offsetBytes_ = required;
    allocations_.push_back({allocation, size});
    return allocation;
}

void LinearAllocator::Free(void* /*pointer*/) {
    // Linear allocator frees memory in bulk via Reset().
}

std::size_t LinearAllocator::GetAllocatedSize(void* pointer) const {
    if (pointer == nullptr) {
        return 0;
    }

    const auto* bytePointer = static_cast<std::byte*>(pointer);
    const auto found = std::find_if(
        allocations_.begin(), allocations_.end(),
        [bytePointer](const AllocationRecord& record) { return record.pointer == bytePointer; });
    return found != allocations_.end() ? found->size : 0;
}

void LinearAllocator::Reset() {
    for (const AllocationRecord& record : allocations_) {
        const auto* guard = reinterpret_cast<const std::uint32_t*>(record.pointer + record.size);
        DUCT_ASSERT(*guard == kGuardPattern, "LinearAllocator guard corrupted before reset");
    }

    allocations_.clear();
    offsetBytes_ = 0;
}

std::size_t LinearAllocator::GetCapacity() const noexcept {
    return capacityBytes_;
}

std::size_t LinearAllocator::GetUsedBytes() const noexcept {
    return offsetBytes_;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: value/alignment are distinct; AlignUp(alignment, value) would produce a wrong result
std::size_t LinearAllocator::AlignUp(std::size_t value, std::size_t alignment) {
    const std::size_t mask = alignment - 1U;
    return (value + mask) & ~mask;
}

} // namespace duct::memory
