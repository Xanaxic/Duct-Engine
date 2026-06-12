#include "linear_allocator.h"

#include "checked_math.h"
#include "engine/core/error/assert.h"

#include <algorithm>
#include <cstdint>

namespace duct::memory {

LinearAllocator::LinearAllocator(std::size_t capacityBytes)
    : capacityBytes_(capacityBytes),
      storage_(std::make_unique<std::byte[]>(capacityBytes_)) {
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    ownerThread_ = std::this_thread::get_id();
#endif
    DUCT_ASSERT(capacityBytes_ > sizeof(kGuardPattern), "LinearAllocator capacity too small");
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: size/alignment are distinct allocation parameters; swapping them would produce misaligned memory
void* LinearAllocator::Allocate(std::size_t size, std::size_t alignment,
                                const char* /*debugName*/) {
    CheckOwnerThread();

    DUCT_ASSERT(alignment != 0 && (alignment & (alignment - 1U)) == 0,
                "alignment must be power of two");

    std::size_t alignedOffset = 0;
    if (!CheckedAlignUp(offsetBytes_, alignment, alignedOffset)) {
        Fatal("LinearAllocator", "Frame allocator exhausted");
    }

    std::size_t afterUser = 0;
    if (!CheckedAdd(alignedOffset, size, afterUser)) {
        Fatal("LinearAllocator", "Frame allocator exhausted");
    }

    std::size_t required = 0;
    if (!CheckedAdd(afterUser, sizeof(kGuardPattern), required)) {
        Fatal("LinearAllocator", "Frame allocator exhausted");
    }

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
    CheckOwnerThread();
    // Linear allocator frees memory in bulk via Reset().
}

std::size_t LinearAllocator::GetAllocatedSize(void* pointer) const {
    CheckOwnerThread();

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
    CheckOwnerThread();

    for (const AllocationRecord& record : allocations_) {
        [[maybe_unused]] const auto* guard =
            reinterpret_cast<const std::uint32_t*>(record.pointer + record.size);
        DUCT_ASSERT(*guard == kGuardPattern, "LinearAllocator guard corrupted before reset");
    }

    allocations_.clear();
    offsetBytes_ = 0;
}

std::size_t LinearAllocator::GetCapacity() const noexcept {
    CheckOwnerThread();
    return capacityBytes_;
}

std::size_t LinearAllocator::GetUsedBytes() const noexcept {
    CheckOwnerThread();
    return offsetBytes_;
}

void LinearAllocator::CheckOwnerThread() const noexcept {
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    DUCT_ASSERT(std::this_thread::get_id() == ownerThread_,
                "LinearAllocator: cross-thread access detected");
#endif
}

} // namespace duct::memory
