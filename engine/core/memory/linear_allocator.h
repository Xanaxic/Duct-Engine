#pragma once

#include "allocator.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
#include <thread>
#endif
#include <vector>

namespace duct::memory {

// Not thread-safe by design; single-thread-owned (typical per-frame use). Use DefaultAllocator
// (mutex-guarded) for shared allocation across threads.
class LinearAllocator final : public Allocator {
  public:
    explicit LinearAllocator(std::size_t capacityBytes);

    void* Allocate(std::size_t size, std::size_t alignment = 16,
                   const char* debugName = nullptr) override;
    void Free(void* pointer) override;
    [[nodiscard]] std::size_t GetAllocatedSize(void* pointer) const override;

    void Reset();

    [[nodiscard]] std::size_t GetCapacity() const noexcept;
    [[nodiscard]] std::size_t GetUsedBytes() const noexcept;

  private:
    struct AllocationRecord {
        std::byte* pointer = nullptr;
        std::size_t size = 0;
    };

    static constexpr std::uint32_t kGuardPattern = 0xDEADBEEFU;

    void CheckOwnerThread() const noexcept;

    std::size_t capacityBytes_ = 0;
    std::size_t offsetBytes_ = 0;
    std::unique_ptr<std::byte[]> storage_;
    std::vector<AllocationRecord> allocations_;
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    std::thread::id ownerThread_;
#endif
};

} // namespace duct::memory
