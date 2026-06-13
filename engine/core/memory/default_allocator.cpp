#include "default_allocator.h"

#include "checked_math.h"
#include "engine/core/error/assert.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

#if defined(_WIN32)
#include <malloc.h>
#endif

namespace duct::memory {

namespace {

#if !defined(_WIN32)
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: size/alignment are distinct
// allocation parameters; swapping them would produce misaligned memory
[[nodiscard]] std::size_t AlignSize(std::size_t size, std::size_t alignment) {
    std::size_t alignedSize = 0;
    if (!CheckedAlignUp(size, alignment, alignedSize)) {
        Fatal("DefaultAllocator", "allocation size overflow");
    }
    return alignedSize;
}
#endif

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: size/alignment are distinct
// allocation parameters; same rationale as AlignSize above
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

void* DefaultAllocator::Allocate(const AllocationDesc& desc) {
    if (!IsValidAllocationDomain(desc.domain)) {
        Fatal("DefaultAllocator", "invalid allocation domain");
    }

    const std::size_t size = desc.size;
    const std::size_t alignment = desc.alignment;
    if (alignment == 0 || (alignment & (alignment - 1U)) != 0) {
        Fatal("DefaultAllocator", "alignment must be power of two");
    }

    const std::size_t systemAlignment = std::max<std::size_t>(alignment, alignof(void*));
    void* allocation = AllocateAligned(std::max<std::size_t>(size, 1U), systemAlignment);
    if (allocation == nullptr) {
        Fatal("DefaultAllocator", "Allocate failed");
    }

    const AllocationRecord record{
        allocation, size, alignment, desc.domain, desc.debugName,
    };

    {
        const std::lock_guard<std::mutex> lock(allocationsMutex_);
        allocations_[allocation] = record;
        AddAllocationStats(record);

        const std::size_t total = totalAllocated_.fetch_add(size, std::memory_order_relaxed) + size;
        allocationCount_.fetch_add(1U, std::memory_order_relaxed);

        std::size_t expectedPeak = peakAllocated_.load(std::memory_order_relaxed);
        while (total > expectedPeak &&
               !peakAllocated_.compare_exchange_weak(expectedPeak, total, std::memory_order_relaxed,
                                                     std::memory_order_relaxed)) {
        }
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
        const AllocationRecord record = found->second;
        allocationSize = record.size;
        RemoveAllocationStats(record);
        allocations_.erase(found);

        totalAllocated_.fetch_sub(allocationSize, std::memory_order_relaxed);
        allocationCount_.fetch_sub(1U, std::memory_order_relaxed);
    }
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

    return found->second.size;
}

duct::Result<AllocationReport> DefaultAllocator::ReportLeaks() const {
    AllocationReport report;
    {
        const std::lock_guard<std::mutex> lock(allocationsMutex_);
        report.domains = domainStats_;
        report.liveAllocations.reserve(allocations_.size());
        for (const auto& [_, record] : allocations_) {
            report.liveAllocations.push_back(record);
        }
        report.totalCurrentBytes = totalAllocated_.load(std::memory_order_relaxed);
        report.totalPeakBytes = peakAllocated_.load(std::memory_order_relaxed);
        report.totalLiveAllocationCount = allocationCount_.load(std::memory_order_relaxed);
    }

    return duct::Result<AllocationReport>::Ok(std::move(report));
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

void DefaultAllocator::AddAllocationStats(const AllocationRecord& record) {
    AllocationDomainStats& stats = domainStats_[AllocationDomainIndex(record.domain)];
    stats.currentBytes += record.size;
    stats.peakBytes = std::max(stats.peakBytes, stats.currentBytes);
    ++stats.liveAllocationCount;
}

void DefaultAllocator::RemoveAllocationStats(const AllocationRecord& record) {
    AllocationDomainStats& stats = domainStats_[AllocationDomainIndex(record.domain)];
    if (stats.currentBytes < record.size || stats.liveAllocationCount == 0) {
        Fatal("DefaultAllocator", "allocation statistics underflow");
    }
    stats.currentBytes -= record.size;
    --stats.liveAllocationCount;
}

} // namespace duct::memory
