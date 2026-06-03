#include "default_allocator.h"

#include "checked_math.h"
#include "engine/core/error/assert.h"

#include <algorithm>
#include <cstdlib>

#if defined(_WIN32)
#include <malloc.h>
#endif

namespace duct::memory {

namespace {

#if !defined(_WIN32)
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: size/alignment are distinct allocation parameters; swapping them would produce misaligned memory
[[nodiscard]] std::size_t AlignSize(std::size_t size, std::size_t alignment) {
    std::size_t alignedSize = 0;
    if (!CheckedAlignUp(size, alignment, alignedSize)) {
        Fatal("DefaultAllocator", "allocation size overflow");
    }
    return alignedSize;
}
#endif

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: size/alignment are distinct allocation parameters; same rationale as AlignSize above
[[nodiscard]] void* AllocateAligned(std::size_t size, std::size_t alignment) {
#if defined(_WIN32)
    return _aligned_malloc(size, alignment);
#else
    const std::size_t alignedSize = AlignSize(size, alignment);
    return std::aligned_alloc(alignment, alignedSize);
#endif
}

void FreeAligned(void* pointer) {
#if defined(_WIN32)
    _aligned_free(pointer);
#else
    std::free(pointer);
#endif
}

} // namespace

void* DefaultAllocator::Allocate(std::size_t size, std::size_t alignment,
                                 const char* /*debugName*/) {
    if (alignment == 0 || (alignment & (alignment - 1U)) != 0) {
        Fatal("DefaultAllocator", "alignment must be power of two");
    }

    void* allocation = AllocateAligned(std::max<std::size_t>(size, 1U), alignment);
    if (allocation == nullptr) {
        Fatal("DefaultAllocator", "Allocate failed");
    }

    {
        const std::lock_guard<std::mutex> lock(allocationsMutex_);
        allocations_[allocation] = size;
    }

    const std::size_t total = totalAllocated_.fetch_add(size, std::memory_order_relaxed) + size;
    allocationCount_.fetch_add(1U, std::memory_order_relaxed);

    std::size_t expectedPeak = peakAllocated_.load(std::memory_order_relaxed);
    while (total > expectedPeak &&
           !peakAllocated_.compare_exchange_weak(expectedPeak, total, std::memory_order_relaxed,
                                                 std::memory_order_relaxed)) {
    }

    return allocation;
}

void DefaultAllocator::Free(void* pointer) {
    if (pointer == nullptr) {
        return;
    }

    std::size_t allocationSize = 0;
    {
        const std::lock_guard<std::mutex> lock(allocationsMutex_);
        const auto found = allocations_.find(pointer);
        if (found == allocations_.end()) {
            Fatal("DefaultAllocator", "Free called with unknown pointer");
        }
        allocationSize = found->second;
        allocations_.erase(found);
    }

    totalAllocated_.fetch_sub(allocationSize, std::memory_order_relaxed);
    allocationCount_.fetch_sub(1U, std::memory_order_relaxed);
    FreeAligned(pointer);
}

std::size_t DefaultAllocator::GetAllocatedSize(void* pointer) const {
    if (pointer == nullptr) {
        return 0;
    }

    const std::lock_guard<std::mutex> lock(allocationsMutex_);
    const auto found = allocations_.find(pointer);
    if (found == allocations_.end()) {
        return 0;
    }

    return found->second;
}

std::size_t DefaultAllocator::GetTotalAllocated() const noexcept {
    return totalAllocated_.load(std::memory_order_relaxed);
}

std::size_t DefaultAllocator::GetPeakAllocated() const noexcept {
    return peakAllocated_.load(std::memory_order_relaxed);
}

std::size_t DefaultAllocator::GetAllocationCount() const noexcept {
    return allocationCount_.load(std::memory_order_relaxed);
}

} // namespace duct::memory
