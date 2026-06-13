#include "scratch_allocator.h"

#include "checked_math.h"
#include "engine/core/error/assert.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace duct::memory {

ScratchAllocator::ScratchAllocator(std::size_t capacityBytes) : capacityBytes_(capacityBytes) {
    if (capacityBytes_ <= sizeof(kGuardPattern)) {
        Fatal("ScratchAllocator", "capacity too small");
    }
    storage_ = std::make_unique<std::byte[]>(capacityBytes_);
}

void* ScratchAllocator::Allocate(const AllocationDesc& desc) {
    std::lock_guard lock(mutex_);
    ValidateActiveThreadUnlocked();

    if (!IsValidAllocationDomain(desc.domain)) {
        Fatal("ScratchAllocator", "invalid allocation domain");
    }

    const std::size_t size = desc.size;
    const std::size_t alignment = desc.alignment;
    if (alignment == 0 || (alignment & (alignment - 1U)) != 0) {
        Fatal("ScratchAllocator", "alignment must be power of two");
    }

    const auto baseAddress = reinterpret_cast<std::uintptr_t>(storage_.get());
    const std::size_t misalignment =
        static_cast<std::size_t>((baseAddress + offsetBytes_) & (alignment - 1U));
    const std::size_t padding = misalignment == 0 ? 0 : alignment - misalignment;
    std::size_t alignedOffset = 0;
    if (!CheckedAdd(offsetBytes_, padding, alignedOffset)) {
        Fatal("ScratchAllocator", "Scratch allocator exhausted");
    }

    std::size_t afterUser = 0;
    if (!CheckedAdd(alignedOffset, EffectiveUserBytes(size), afterUser)) {
        Fatal("ScratchAllocator", "Scratch allocator exhausted");
    }

    std::size_t required = 0;
    if (!CheckedAdd(afterUser, sizeof(kGuardPattern), required)) {
        Fatal("ScratchAllocator", "Scratch allocator exhausted");
    }

    if (required > capacityBytes_) {
        Fatal("ScratchAllocator", "Scratch allocator exhausted");
    }

    std::byte* allocation = storage_.get() + alignedOffset;
    std::byte* guard = allocation + EffectiveUserBytes(size);
    AllocationRecord record{
        allocation, size, alignment, AllocationDomain::Frame, desc.debugName,
    };
    try {
        allocations_.push_back(record);
    } catch (...) {
        Fatal("ScratchAllocator", "failed to record scratch allocation");
    }

    WriteGuardUnlocked(guard);
    offsetBytes_ = required;
    highWaterBytes_ = std::max(highWaterBytes_, offsetBytes_);
    AddAllocationStats(record);
    return allocation;
}

void ScratchAllocator::Free(void* /*pointer*/) {
    std::lock_guard lock(mutex_);
    ValidateActiveThreadUnlocked();
    // Scratch memory is released in bulk by ResetToMark()/Reset().
}

std::size_t ScratchAllocator::GetAllocatedSize(void* pointer) const {
    std::lock_guard lock(mutex_);

    if (pointer == nullptr) {
        return 0;
    }

    const auto found = std::find_if(
        allocations_.begin(), allocations_.end(),
        [pointer](const AllocationRecord& record) { return record.pointer == pointer; });
    return found != allocations_.end() ? found->size : 0;
}

duct::Result<AllocationReport> ScratchAllocator::ReportLeaks() const {
    std::lock_guard lock(mutex_);

    AllocationReport report;
    report.domains = domainStats_;
    report.liveAllocations = allocations_;
    report.totalCurrentBytes = currentAllocatedBytes_;
    report.totalPeakBytes = peakAllocatedBytes_;
    report.totalLiveAllocationCount = allocations_.size();
    return duct::Result<AllocationReport>::Ok(std::move(report));
}

auto ScratchAllocator::MarkScope() -> Mark {
    std::lock_guard lock(mutex_);

    const std::thread::id currentThread = std::this_thread::get_id();
    if (scopeDepth_ == 0) {
        activeThreadId_ = currentThread;
    } else if (activeThreadId_ != currentThread) {
        Fatal("ScratchAllocator", "scratch scope entered concurrently from another thread");
    }

    const Mark mark{offsetBytes_, allocations_.size(), scopeDepth_};
    ++scopeDepth_;
    return mark;
}

void ScratchAllocator::ResetToMark(Mark mark) noexcept {
    std::lock_guard lock(mutex_);

    if (scopeDepth_ == 0 || activeThreadId_ != std::this_thread::get_id() ||
        mark.scopeDepth + 1U != scopeDepth_ || mark.allocationCount > allocations_.size() ||
        mark.offsetBytes > offsetBytes_) {
        Fatal("ScratchAllocator", "invalid scratch reset mark");
    }

    ValidateGuardsFromUnlocked(mark.allocationCount);
    while (allocations_.size() > mark.allocationCount) {
        RemoveAllocationStats(allocations_.back());
        allocations_.pop_back();
    }
    PoisonRangeUnlocked(mark.offsetBytes, offsetBytes_);
    offsetBytes_ = mark.offsetBytes;

    --scopeDepth_;
    if (scopeDepth_ == 0) {
        activeThreadId_ = std::thread::id{};
    }
}

void ScratchAllocator::Reset() noexcept {
    std::lock_guard lock(mutex_);

    if (scopeDepth_ != 0) {
        Fatal("ScratchAllocator", "cannot reset active scratch scope");
    }

    ValidateGuardsFromUnlocked(0);
    allocations_.clear();
    for (AllocationDomainStats& stats : domainStats_) {
        stats.currentBytes = 0;
        stats.liveAllocationCount = 0;
    }
    currentAllocatedBytes_ = 0;
    PoisonRangeUnlocked(0, offsetBytes_);
    offsetBytes_ = 0;
    scopeDepth_ = 0;
    activeThreadId_ = std::thread::id{};
}

std::size_t ScratchAllocator::GetCapacity() const noexcept {
    std::lock_guard lock(mutex_);
    return capacityBytes_;
}

std::size_t ScratchAllocator::GetUsedBytes() const noexcept {
    std::lock_guard lock(mutex_);
    return offsetBytes_;
}

std::size_t ScratchAllocator::GetHighWaterBytes() const noexcept {
    std::lock_guard lock(mutex_);
    return highWaterBytes_;
}

std::size_t ScratchAllocator::EffectiveUserBytes(std::size_t size) noexcept {
    return std::max<std::size_t>(size, 1U);
}

void ScratchAllocator::AddAllocationStats(const AllocationRecord& record) {
    AllocationDomainStats& stats = domainStats_[AllocationDomainIndex(record.domain)];
    stats.currentBytes += record.size;
    stats.peakBytes = std::max(stats.peakBytes, stats.currentBytes);
    ++stats.liveAllocationCount;

    currentAllocatedBytes_ += record.size;
    peakAllocatedBytes_ = std::max(peakAllocatedBytes_, currentAllocatedBytes_);
}

void ScratchAllocator::RemoveAllocationStats(const AllocationRecord& record) noexcept {
    AllocationDomainStats& stats = domainStats_[AllocationDomainIndex(record.domain)];
    if (stats.currentBytes < record.size || stats.liveAllocationCount == 0 ||
        currentAllocatedBytes_ < record.size) {
        Fatal("ScratchAllocator", "allocation statistics underflow");
    }
    stats.currentBytes -= record.size;
    --stats.liveAllocationCount;
    currentAllocatedBytes_ -= record.size;
}

void ScratchAllocator::WriteGuardUnlocked(std::byte* guard) const noexcept {
    std::memcpy(guard, &kGuardPattern, sizeof(kGuardPattern));
}

bool ScratchAllocator::GuardMatchesUnlocked(const std::byte* guard) const noexcept {
    std::uint32_t value = 0;
    std::memcpy(&value, guard, sizeof(value));
    return value == kGuardPattern;
}

void ScratchAllocator::ValidateActiveThreadUnlocked() const {
    if (scopeDepth_ == 0 || activeThreadId_ != std::this_thread::get_id()) {
        Fatal("ScratchAllocator", "scratch allocation requires an active scratch scope");
    }
}

void ScratchAllocator::ValidateGuardsFromUnlocked(std::size_t allocationIndex) const {
    for (std::size_t index = allocationIndex; index < allocations_.size(); ++index) {
        const AllocationRecord& record = allocations_[index];
        const auto* recordPointer = static_cast<const std::byte*>(record.pointer);
        const auto* guard = recordPointer + EffectiveUserBytes(record.size);
        if (!GuardMatchesUnlocked(guard)) {
            Fatal("ScratchAllocator", "scratch guard corrupted before reset");
        }
    }
}

void ScratchAllocator::PoisonRangeUnlocked(std::size_t beginOffset,
                                           std::size_t endOffset) noexcept {
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    if (beginOffset < endOffset && endOffset <= capacityBytes_) {
        std::memset(storage_.get() + beginOffset, static_cast<int>(kPoisonPattern),
                    endOffset - beginOffset);
    }
#else
    (void)beginOffset;
    (void)endOffset;
#endif
}

ScratchScope::ScratchScope(ScratchAllocator& allocator)
    : allocator_(&allocator), mark_(allocator.MarkScope()) {}

ScratchScope::~ScratchScope() noexcept {
    if (allocator_ != nullptr) {
        allocator_->ResetToMark(mark_);
    }
}

} // namespace duct::memory
