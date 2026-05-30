#include "pool_allocator.h"

#include "engine/core/error/assert.h"

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace duct::memory {

namespace {

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: value/alignment are distinct; AlignUp(alignment, value) would produce a wrong result
[[nodiscard]] std::size_t AlignUp(std::size_t value, std::size_t alignment) {
    const std::size_t mask = alignment - 1U;
    return (value + mask) & ~mask;
}

} // namespace

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: blockSize/maxBlocks are distinct pool parameters; swapping them would produce a pool with wrong block size and capacity
PoolAllocator::PoolAllocator(std::size_t blockSize, std::size_t maxBlocks)
    : blockSize_(std::max(blockSize, sizeof(void*))),
      userOffset_(AlignUp(sizeof(void*) + kGuardBytes, alignof(std::max_align_t))),
      blockStride_(AlignUp(userOffset_ + blockSize_ + kGuardBytes, alignof(std::max_align_t))),
      maxBlocks_(maxBlocks), storage_(std::make_unique<std::byte[]>(blockStride_ * maxBlocks)) {
    DUCT_ASSERT(maxBlocks_ > 0, "PoolAllocator requires at least one block");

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
    DUCT_ASSERT(size <= blockSize_, "PoolAllocator allocation exceeds block size");
    DUCT_ASSERT(alignment != 0 && (alignment & (alignment - 1U)) == 0,
                "alignment must be power of two");
    DUCT_ASSERT(alignment <= alignof(std::max_align_t),
                "PoolAllocator only supports up to max_align_t");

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
    if (pointer == nullptr) {
        return;
    }

    std::byte* block = ToBlock(pointer);
    DUCT_ASSERT(IsFromPool(block), "PoolAllocator::Free pointer is out of range");

    const std::size_t byteOffset = static_cast<std::size_t>(block - storage_.get());
    DUCT_ASSERT(byteOffset % blockStride_ == 0, "PoolAllocator::Free pointer is misaligned");

    auto* frontGuard =
        reinterpret_cast<std::uint32_t*>(static_cast<std::byte*>(pointer) - kGuardBytes);
    auto* backGuard =
        reinterpret_cast<std::uint32_t*>(static_cast<std::byte*>(pointer) + blockSize_);
    DUCT_ASSERT(*frontGuard == kGuardPattern, "PoolAllocator front guard corrupted");
    DUCT_ASSERT(*backGuard == kGuardPattern, "PoolAllocator back guard corrupted");

    *reinterpret_cast<void**>(block) = freeList_;
    freeList_ = block;

    DUCT_ASSERT(usedBlocks_ > 0, "PoolAllocator free underflow");
    --usedBlocks_;
}

std::size_t PoolAllocator::GetAllocatedSize(void* pointer) const {
    if (pointer == nullptr) {
        return 0;
    }

    const std::byte* block = ToBlock(pointer);
    if (!IsFromPool(block)) {
        return 0;
    }

    const std::size_t byteOffset = static_cast<std::size_t>(block - storage_.get());
    if (byteOffset % blockStride_ != 0) {
        return 0;
    }

    return blockSize_;
}

std::size_t PoolAllocator::GetCapacity() const noexcept {
    return maxBlocks_;
}

std::size_t PoolAllocator::GetUsedBlocks() const noexcept {
    return usedBlocks_;
}

std::byte* PoolAllocator::ToBlock(void* userPointer) const {
    return static_cast<std::byte*>(userPointer) - userOffset_;
}

bool PoolAllocator::IsFromPool(const std::byte* block) const {
    const std::byte* begin = storage_.get();
    const std::byte* end = begin + blockStride_ * maxBlocks_;
    return block >= begin && block < end;
}

} // namespace duct::memory
