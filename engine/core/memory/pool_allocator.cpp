#include "pool_allocator.h"

#include "checked_math.h"
#include "engine/core/error/assert.h"

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace duct::memory {

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: blockSize/maxBlocks are distinct pool parameters; swapping them would produce a pool with wrong block size and capacity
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

    std::byte* cursor = storage_.get();
    for (std::size_t index = 0; index < maxBlocks_; ++index) {
        void* next = index + 1U < maxBlocks_ ? static_cast<void*>(cursor + blockStride_) : nullptr;
        *reinterpret_cast<void**>(cursor) = next;
        cursor += blockStride_;
    }

    freeList_ = storage_.get();
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: size/alignment are distinct allocation parameters; same rationale as AlignUp above
void* PoolAllocator::Allocate(std::size_t size, std::size_t alignment, const char* /*debugName*/) {
    CheckOwnerThread();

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
    auto* user = blockBytes + userOffset_;
    auto* frontGuard = reinterpret_cast<std::uint32_t*>(user - kGuardBytes);
    auto* backGuard = reinterpret_cast<std::uint32_t*>(user + blockSize_);

    DUCT_ASSERT(reinterpret_cast<std::uintptr_t>(user) % alignment == 0,
                "PoolAllocator returned misaligned memory");
    *frontGuard = kGuardPattern;
    *backGuard = kGuardPattern;
    ++usedBlocks_;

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

    [[maybe_unused]] auto* frontGuard =
        reinterpret_cast<std::uint32_t*>(static_cast<std::byte*>(pointer) - kGuardBytes);
    [[maybe_unused]] auto* backGuard =
        reinterpret_cast<std::uint32_t*>(static_cast<std::byte*>(pointer) + blockSize_);
    DUCT_ASSERT(*frontGuard == kGuardPattern, "PoolAllocator front guard corrupted");
    DUCT_ASSERT(*backGuard == kGuardPattern, "PoolAllocator back guard corrupted");

    if (usedBlocks_ == 0) {
        Fatal("PoolAllocator", "free underflow");
    }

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

    return blockSize_;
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

void PoolAllocator::CheckOwnerThread() const noexcept {
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    DUCT_ASSERT(std::this_thread::get_id() == ownerThread_,
                "PoolAllocator: cross-thread access detected");
#endif
}

} // namespace duct::memory
