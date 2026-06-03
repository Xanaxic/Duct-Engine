#pragma once

#include "allocator.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
#include <thread>
#endif

namespace duct::memory {

// Not thread-safe by design; single-thread-owned. Use DefaultAllocator (mutex-guarded) for
// shared allocation across threads.
class PoolAllocator final : public Allocator {
  public:
    PoolAllocator(std::size_t blockSize, std::size_t maxBlocks);

    void* Allocate(std::size_t size, std::size_t alignment = 16,
                   const char* debugName = nullptr) override;
    void Free(void* pointer) override;
    [[nodiscard]] std::size_t GetAllocatedSize(void* pointer) const override;

    [[nodiscard]] std::size_t GetCapacity() const noexcept;
    [[nodiscard]] std::size_t GetUsedBlocks() const noexcept;

  private:
    static constexpr std::uint32_t kGuardPattern = 0xDEADBEEFU;
    static constexpr std::size_t kGuardBytes = sizeof(std::uint32_t);

    [[nodiscard]] bool TryGetBlock(void* userPointer, std::byte*& outBlock) const noexcept;
    void CheckOwnerThread() const noexcept;

    std::size_t blockSize_ = 0;
    std::size_t userOffset_ = 0;
    std::size_t blockStride_ = 0;
    std::size_t maxBlocks_ = 0;
    std::size_t usedBlocks_ = 0;

    std::unique_ptr<std::byte[]> storage_;
    void* freeList_ = nullptr;
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    std::thread::id ownerThread_;
#endif
};

} // namespace duct::memory
