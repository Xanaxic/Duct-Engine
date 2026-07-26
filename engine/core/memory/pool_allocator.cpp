#include "pool_allocator.h"

#include "checked_math.h"
#include "engine/core/error/assert.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <utility>

namespace duct::memory {

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: blockSize/maxBlocks are distinct
// pool parameters; swapping them would produce a pool with wrong block size and capacity
PoolAllocator::PoolAllocator(std::size_t blockSize, std::size_t maxBlocks)
    : blockSize_(std::max(blockSize, sizeof(void*))), maxBlocks_(maxBlocks) {
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    ownerThread_ = std::this_thread::get_id();
#endif
    if (maxBlocks_ == 0) {
        Fatal("PoolAllocator", "requires at least one block");
    }

    std::size_t headerAndFrontGuard = 0;
    if (!CheckedAdd(sizeof(void*), kGuardBytes, headerAndFrontGuard) ||
        !CheckedAlignUp(headerAndFrontGuard, alignof(std::max_align_t), userOffset_)) {
        Fatal("PoolAllocator", "capacity overflow");
    }

    std::size_t userAndBackGuard = 0;
    std::size_t unalignedStride = 0;
    if (!CheckedAdd(userOffset_, blockSize_, userAndBackGuard) ||
        !CheckedAdd(userAndBackGuard, kGuardBytes, unalignedStride) ||
        !CheckedAlignUp(unalignedStride, alignof(std::max_align_t), blockStride_)) {
        Fatal("PoolAllocator", "capacity overflow");
    }

    std::size_t totalBytes = 0;
    if (!CheckedMul(blockStride_, maxBlocks_, totalBytes)) {
        Fatal("PoolAllocator", "capacity overflow");
    }

    storage_ = std::make_unique<std::byte[]>(totalBytes);
    blockRecords_.resize(maxBlocks_);
    blockAllocated_.resize(maxBlocks_, 0U);

    std::byte* cursor = storage_.get();
    for (std::size_t index = 0; index < maxBlocks_; ++index) {
        void* next = index + 1U < maxBlocks_ ? static_cast<void*>(cursor + blockStride_) : nullptr;
        *reinterpret_cast<void**>(cursor) = next;
        cursor += blockStride_;
    }

    freeList_ = storage_.get();
}

void* PoolAllocator::Allocate(const AllocationDesc& desc) {
    CheckOwnerThread();

    if (!IsValidAllocationDomain(desc.domain)) {
        Fatal("PoolAllocator", "invalid allocation domain");
    }

    const std::size_t size = desc.size;
    const std::size_t alignment = desc.alignment;
    if (size > blockSize_) {
        Fatal("PoolAllocator", "allocation exceeds block size");
    }
    if (alignment == 0 || (alignment & (alignment - 1U)) != 0) {
        Fatal("PoolAllocator", "alignment must be power of two");
    }
    if (alignment > alignof(std::max_align_t)) {
        Fatal("PoolAllocator", "alignment exceeds max_align_t");
    }

    if (freeList_ == nullptr) {
        Fatal("PoolAllocator", "Pool exhausted");
    }

    void* block = freeList_;
    freeList_ = *reinterpret_cast<void**>(freeList_);

    auto* blockBytes = static_cast<std::byte*>(block);
    const std::size_t blockIndex = GetBlockIndex(blockBytes);
    if (blockAllocated_[blockIndex] != 0U) {
        Fatal("PoolAllocator", "free list contains allocated block");
    }

    auto* user = blockBytes + userOffset_;
    auto* frontGuard = user - kGuardBytes;
    auto* backGuard = user + size;

    DUCT_ASSERT(reinterpret_cast<std::uintptr_t>(user) % alignment == 0,
                "PoolAllocator returned misaligned memory");
    WriteGuard(frontGuard);
    WriteGuard(backGuard);
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    PoisonTail(blockBytes, user, size);
#endif
    ++usedBlocks_;

    AllocationRecord record{
        user, size, alignment, desc.domain, desc.debugName,
    };
    blockRecords_[blockIndex] = record;
    blockAllocated_[blockIndex] = 1U;
    AddAllocationStats(record);

    return user;
}

void PoolAllocator::Free(void* pointer) {
    CheckOwnerThread();

    if (pointer == nullptr) {
        return;
    }

    std::byte* block = nullptr;
    if (!TryGetBlock(pointer, block)) {
        Fatal("PoolAllocator", "Free pointer is out of range");
    }

    const std::size_t byteOffset = static_cast<std::size_t>(block - storage_.get());
    if (byteOffset % blockStride_ != 0) {
        Fatal("PoolAllocator", "Free pointer is misaligned");
    }
    const std::size_t blockIndex = GetBlockIndex(block);
    if (blockAllocated_[blockIndex] == 0U) {
        Fatal("PoolAllocator", "Free pointer is not allocated");
    }

    const AllocationRecord record = blockRecords_[blockIndex];
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    auto* user = static_cast<std::byte*>(pointer);
    DUCT_ASSERT(GuardMatches(user - kGuardBytes), "PoolAllocator front guard corrupted");
    DUCT_ASSERT(GuardMatches(user + record.size), "PoolAllocator back guard corrupted");
    DUCT_ASSERT(TailPoisonMatches(block, user, record.size), "PoolAllocator tail poison corrupted");
#endif

    if (usedBlocks_ == 0) {
        Fatal("PoolAllocator", "free underflow");
    }

    RemoveAllocationStats(record);
    blockRecords_[blockIndex] = {};
    blockAllocated_[blockIndex] = 0U;

    *reinterpret_cast<void**>(block) = freeList_;
    freeList_ = block;
    --usedBlocks_;
}

std::size_t PoolAllocator::GetAllocatedSize(void* pointer) const {
    CheckOwnerThread();

    if (pointer == nullptr) {
        return 0;
    }

    std::byte* block = nullptr;
    if (!TryGetBlock(pointer, block)) {
        return 0;
    }

    const std::size_t byteOffset = static_cast<std::size_t>(block - storage_.get());
    if (byteOffset % blockStride_ != 0) {
        return 0;
    }

    const std::size_t blockIndex = GetBlockIndex(block);
    return blockAllocated_[blockIndex] != 0U ? blockRecords_[blockIndex].size : 0;
}

duct::Result<AllocationReport> PoolAllocator::ReportLeaks() const {
    CheckOwnerThread();

    AllocationReport report;
    report.domains = domainStats_;
    report.liveAllocations.reserve(usedBlocks_);
    for (std::size_t index = 0; index < maxBlocks_; ++index) {
        if (blockAllocated_[index] != 0U) {
            report.liveAllocations.push_back(blockRecords_[index]);
        }
    }
    report.totalCurrentBytes = currentAllocatedBytes_;
    report.totalPeakBytes = peakAllocatedBytes_;
    report.totalLiveAllocationCount = usedBlocks_;
    return duct::Result<AllocationReport>::Ok(std::move(report));
}

std::size_t PoolAllocator::GetCapacity() const noexcept {
    CheckOwnerThread();
    return maxBlocks_;
}

std::size_t PoolAllocator::GetUsedBlocks() const noexcept {
    CheckOwnerThread();
    return usedBlocks_;
}

bool PoolAllocator::TryGetBlock(void* userPointer, std::byte*& outBlock) const noexcept {
    outBlock = nullptr;

    const auto userAddress = reinterpret_cast<std::uintptr_t>(userPointer);
    const auto storageBegin = reinterpret_cast<std::uintptr_t>(storage_.get());
    const auto userBegin = storageBegin + userOffset_;
    const auto storageEnd = storageBegin + (blockStride_ * maxBlocks_);
    if (userAddress < userBegin || userAddress >= storageEnd) {
        return false;
    }

    outBlock = reinterpret_cast<std::byte*>(userAddress - userOffset_);
    return true;
}

std::size_t PoolAllocator::GetBlockIndex(const std::byte* block) const noexcept {
    return static_cast<std::size_t>(block - storage_.get()) / blockStride_;
}

void PoolAllocator::WriteGuard(std::byte* guard) noexcept {
    const std::uint32_t pattern = kGuardPattern;
    std::memcpy(guard, &pattern, kGuardBytes);
}

bool PoolAllocator::GuardMatches(const std::byte* guard) noexcept {
    std::uint32_t value = 0;
    std::memcpy(&value, guard, kGuardBytes);
    return value == kGuardPattern;
}

void PoolAllocator::PoisonTail(std::byte* block, std::byte* user, std::size_t size) const noexcept {
    std::byte* tailBegin = user + size + kGuardBytes;
    std::byte* tailEnd = block + blockStride_;
    if (tailBegin < tailEnd) {
        std::memset(tailBegin, 0xA5, static_cast<std::size_t>(tailEnd - tailBegin));
    }
}

bool PoolAllocator::TailPoisonMatches(const std::byte* block, const std::byte* user,
                                      std::size_t size) const noexcept {
    const std::byte* tailBegin = user + size + kGuardBytes;
    const std::byte* tailEnd = block + blockStride_;
    if (tailBegin >= tailEnd) {
        return true;
    }
    return std::all_of(tailBegin, tailEnd,
                       [](std::byte value) { return value == kTailPoisonPattern; });
}

void PoolAllocator::AddAllocationStats(const AllocationRecord& record) {
    AllocationDomainStats& stats = domainStats_[AllocationDomainIndex(record.domain)];
    stats.currentBytes += record.size;
    stats.peakBytes = std::max(stats.peakBytes, stats.currentBytes);
    ++stats.liveAllocationCount;

    currentAllocatedBytes_ += record.size;
    peakAllocatedBytes_ = std::max(peakAllocatedBytes_, currentAllocatedBytes_);
}

void PoolAllocator::RemoveAllocationStats(const AllocationRecord& record) {
    AllocationDomainStats& stats = domainStats_[AllocationDomainIndex(record.domain)];
    if (stats.currentBytes < record.size || stats.liveAllocationCount == 0 ||
        currentAllocatedBytes_ < record.size) {
        Fatal("PoolAllocator", "allocation statistics underflow");
    }
    stats.currentBytes -= record.size;
    --stats.liveAllocationCount;
    currentAllocatedBytes_ -= record.size;
}

void PoolAllocator::CheckOwnerThread() const noexcept {
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    DUCT_ASSERT(std::this_thread::get_id() == ownerThread_,
                "PoolAllocator: cross-thread access detected");
#endif
}

} // namespace duct::memory
