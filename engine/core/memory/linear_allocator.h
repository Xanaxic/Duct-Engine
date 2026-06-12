#pragma once

#include "allocator.h"

#include <array>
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

    using Allocator::Allocate;

    void* Allocate(const AllocationDesc& desc) override;
    void Free(void* pointer) override;
    [[nodiscard]] std::size_t GetAllocatedSize(void* pointer) const override;
    [[nodiscard]] duct::Result<AllocationReport> ReportLeaks() const override;

    void Reset();

    [[nodiscard]] std::size_t GetCapacity() const noexcept;
    [[nodiscard]] std::size_t GetUsedBytes() const noexcept;

  private:
    static constexpr std::uint32_t kGuardPattern = 0xDEADBEEFU;

    void AddAllocationStats(const AllocationRecord& record);
    void ClearCurrentAllocationStats();
    void CheckOwnerThread() const noexcept;

    std::size_t capacityBytes_ = 0;
    std::size_t offsetBytes_ = 0;
    std::size_t currentAllocatedBytes_ = 0;
    std::size_t peakAllocatedBytes_ = 0;
    std::unique_ptr<std::byte[]> storage_;
    std::vector<AllocationRecord> allocations_;
    std::array<AllocationDomainStats, kAllocationDomainCount> domainStats_{};
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    std::thread::id ownerThread_;
#endif
};

} // namespace duct::memory
