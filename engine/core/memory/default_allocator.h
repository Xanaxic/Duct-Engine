#pragma once

#include "allocator.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <mutex>
#include <unordered_map>

namespace duct::memory {

class DefaultAllocator final : public Allocator {
  public:
    using Allocator::Allocate;

    void* Allocate(const AllocationDesc& desc) override;
    void Free(void* pointer) override;
    [[nodiscard]] std::size_t GetAllocatedSize(void* pointer) const override;
    [[nodiscard]] duct::Result<AllocationReport> ReportLeaks() const override;

    [[nodiscard]] std::size_t GetTotalAllocated() const noexcept;
    [[nodiscard]] std::size_t GetPeakAllocated() const noexcept;
    [[nodiscard]] std::size_t GetAllocationCount() const noexcept;

  private:
    void AddAllocationStats(const AllocationRecord& record);
    void RemoveAllocationStats(const AllocationRecord& record);

    mutable std::mutex allocationsMutex_;
    std::unordered_map<void*, AllocationRecord> allocations_;
    std::array<AllocationDomainStats, kAllocationDomainCount> domainStats_{};

    std::atomic<std::size_t> totalAllocated_ = 0;
    std::atomic<std::size_t> peakAllocated_ = 0;
    std::atomic<std::size_t> allocationCount_ = 0;
};

} // namespace duct::memory
