#pragma once

#include "allocator.h"

#include <atomic>
#include <cstddef>
#include <unordered_map>
#include <mutex>

namespace duct {
namespace memory {

class DefaultAllocator final : public Allocator {
public:
    void* Allocate(
        std::size_t size, std::size_t alignment = 16, const char* debugName = nullptr) override;
    void Free(void* pointer) override;
    [[nodiscard]] std::size_t GetAllocatedSize(void* pointer) const override;

    [[nodiscard]] std::size_t GetTotalAllocated() const noexcept;
    [[nodiscard]] std::size_t GetPeakAllocated() const noexcept;
    [[nodiscard]] std::size_t GetAllocationCount() const noexcept;

private:
    mutable std::mutex allocationsMutex_;
    std::unordered_map<void*, std::size_t> allocations_;

    std::atomic<std::size_t> totalAllocated_ = 0;
    std::atomic<std::size_t> peakAllocated_ = 0;
    std::atomic<std::size_t> allocationCount_ = 0;
};

} // namespace memory
} // namespace duct
