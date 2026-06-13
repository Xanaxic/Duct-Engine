#include "linear_allocator.h"

#include "checked_math.h"
#include "engine/core/error/assert.h"

#include <algorithm>
#include <cstdint>
#include <utility>

namespace duct::memory {

LinearAllocator::LinearAllocator(std::size_t capacityBytes) : capacityBytes_(capacityBytes) {
    if (capacityBytes_ <= sizeof(kGuardPattern)) {
        Fatal("LinearAllocator", "capacity too small");
    }
    storage_ = std::make_unique<std::byte[]>(capacityBytes_);
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    ownerThread_ = std::this_thread::get_id();
#endif
}

void* LinearAllocator::Allocate(const AllocationDesc& desc) {
    CheckOwnerThread();

    if (!IsValidAllocationDomain(desc.domain)) {
        Fatal("LinearAllocator", "invalid allocation domain");
    }

    const std::size_t size = desc.size;
    const std::size_t alignment = desc.alignment;
    if (alignment == 0 || (alignment & (alignment - 1U)) != 0) {
        Fatal("LinearAllocator", "alignment must be power of two");
    }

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
    AllocationRecord record{
        allocation, size, alignment, desc.domain, desc.debugName,
    };
    allocations_.push_back(record);
    AddAllocationStats(record);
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

    const auto found = std::find_if(
        allocations_.begin(), allocations_.end(),
        [pointer](const AllocationRecord& record) { return record.pointer == pointer; });
    return found != allocations_.end() ? found->size : 0;
}

duct::Result<AllocationReport> LinearAllocator::ReportLeaks() const {
    CheckOwnerThread();

    AllocationReport report;
    report.domains = domainStats_;
    report.liveAllocations = allocations_;
    report.totalCurrentBytes = currentAllocatedBytes_;
    report.totalPeakBytes = peakAllocatedBytes_;
    report.totalLiveAllocationCount = allocations_.size();
    return duct::Result<AllocationReport>::Ok(std::move(report));
}

void LinearAllocator::Reset() {
    CheckOwnerThread();

    for (const AllocationRecord& record : allocations_) {
        const auto* recordPointer = static_cast<const std::byte*>(record.pointer);
        [[maybe_unused]] const auto* guard =
            reinterpret_cast<const std::uint32_t*>(recordPointer + record.size);
        DUCT_ASSERT(*guard == kGuardPattern, "LinearAllocator guard corrupted before reset");
    }

    allocations_.clear();
    ClearCurrentAllocationStats();
    currentAllocatedBytes_ = 0;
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

void LinearAllocator::AddAllocationStats(const AllocationRecord& record) {
    AllocationDomainStats& stats = domainStats_[AllocationDomainIndex(record.domain)];
    stats.currentBytes += record.size;
    stats.peakBytes = std::max(stats.peakBytes, stats.currentBytes);
    ++stats.liveAllocationCount;

    currentAllocatedBytes_ += record.size;
    peakAllocatedBytes_ = std::max(peakAllocatedBytes_, currentAllocatedBytes_);
}

void LinearAllocator::ClearCurrentAllocationStats() {
    for (AllocationDomainStats& stats : domainStats_) {
        stats.currentBytes = 0;
        stats.liveAllocationCount = 0;
    }
}

void LinearAllocator::CheckOwnerThread() const noexcept {
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    DUCT_ASSERT(std::this_thread::get_id() == ownerThread_,
                "LinearAllocator: cross-thread access detected");
#endif
}

} // namespace duct::memory
