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

// Not thread-safe by design; single-thread-owned. Use DefaultAllocator (mutex-guarded) for
// shared allocation across threads.
class PoolAllocator final : public Allocator {
  public:
    PoolAllocator(std::size_t blockSize, std::size_t maxBlocks);

    using Allocator::Allocate;

    void* Allocate(const AllocationDesc& desc) override;
    void Free(void* pointer) override;
    [[nodiscard]] std::size_t GetAllocatedSize(void* pointer) const override;
    [[nodiscard]] duct::Result<AllocationReport> ReportLeaks() const override;

    [[nodiscard]] std::size_t GetCapacity() const noexcept;
    [[nodiscard]] std::size_t GetUsedBlocks() const noexcept;

  private:
    static constexpr std::uint32_t kGuardPattern = 0xDEADBEEFU;
    static constexpr std::size_t kGuardBytes = sizeof(std::uint32_t);
    static constexpr std::byte kTailPoisonPattern{0xA5};

    static void WriteGuard(std::byte* guard) noexcept;
    [[nodiscard]] static bool GuardMatches(const std::byte* guard) noexcept;
    void PoisonTail(std::byte* block, std::byte* user, std::size_t size) const noexcept;
    [[nodiscard]] bool TailPoisonMatches(const std::byte* block, const std::byte* user,
                                         std::size_t size) const noexcept;
    [[nodiscard]] bool TryGetBlock(void* userPointer, std::byte*& outBlock) const noexcept;
    [[nodiscard]] std::size_t GetBlockIndex(const std::byte* block) const noexcept;
    void AddAllocationStats(const AllocationRecord& record);
    void RemoveAllocationStats(const AllocationRecord& record);
    void CheckOwnerThread() const noexcept;

    std::size_t blockSize_ = 0;
    std::size_t userOffset_ = 0;
    std::size_t blockStride_ = 0;
    std::size_t maxBlocks_ = 0;
    std::size_t usedBlocks_ = 0;

    std::unique_ptr<std::byte[]> storage_;
    std::vector<AllocationRecord> blockRecords_;
    std::vector<std::uint8_t> blockAllocated_;
    std::array<AllocationDomainStats, kAllocationDomainCount> domainStats_{};
    std::size_t currentAllocatedBytes_ = 0;
    std::size_t peakAllocatedBytes_ = 0;
    void* freeList_ = nullptr;
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    std::thread::id ownerThread_;
#endif
};

} // namespace duct::memory
