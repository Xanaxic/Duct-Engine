#pragma once

#include "allocator.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace duct::memory {

class ScratchAllocator final : public Allocator {
  public:
    struct Mark {
        std::size_t offsetBytes = 0;
        std::size_t allocationCount = 0;
        std::uint32_t scopeDepth = 0;
    };

    explicit ScratchAllocator(std::size_t capacityBytes);

    using Allocator::Allocate;

    void* Allocate(const AllocationDesc& desc) override;
    void Free(void* pointer) override;
    [[nodiscard]] std::size_t GetAllocatedSize(void* pointer) const override;
    [[nodiscard]] duct::Result<AllocationReport> ReportLeaks() const override;

    [[nodiscard]] Mark MarkScope();
    void ResetToMark(Mark mark) noexcept;
    void Reset() noexcept;

    [[nodiscard]] std::size_t GetCapacity() const noexcept;
    [[nodiscard]] std::size_t GetUsedBytes() const noexcept;
    [[nodiscard]] std::size_t GetHighWaterBytes() const noexcept;

  private:
    static constexpr std::uint32_t kGuardPattern = 0x51A7C0DEU;
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    static constexpr std::byte kPoisonPattern{0xDD};
#endif

    [[nodiscard]] static std::size_t EffectiveUserBytes(std::size_t size) noexcept;
    void AddAllocationStats(const AllocationRecord& record);
    void RemoveAllocationStats(const AllocationRecord& record) noexcept;
    void WriteGuardUnlocked(std::byte* guard) const noexcept;
    [[nodiscard]] bool GuardMatchesUnlocked(const std::byte* guard) const noexcept;
    void ValidateActiveThreadUnlocked() const;
    void ValidateGuardsFromUnlocked(std::size_t allocationIndex) const;
    void PoisonRangeUnlocked(std::size_t beginOffset, std::size_t endOffset) noexcept;

    std::size_t capacityBytes_ = 0;
    std::size_t offsetBytes_ = 0;
    std::size_t currentAllocatedBytes_ = 0;
    std::size_t peakAllocatedBytes_ = 0;
    std::size_t highWaterBytes_ = 0;
    std::unique_ptr<std::byte[]> storage_;
    std::vector<AllocationRecord> allocations_;
    std::array<AllocationDomainStats, kAllocationDomainCount> domainStats_{};
    mutable std::mutex mutex_;
    std::thread::id activeThreadId_{};
    std::uint32_t scopeDepth_ = 0;
};

class ScratchScope final {
  public:
    explicit ScratchScope(ScratchAllocator& allocator);
    ~ScratchScope() noexcept;

    ScratchScope(const ScratchScope&) = delete;
    auto operator=(const ScratchScope&) -> ScratchScope& = delete;

    ScratchScope(ScratchScope&&) = delete;
    auto operator=(ScratchScope&&) -> ScratchScope& = delete;

  private:
    ScratchAllocator* allocator_ = nullptr;
    ScratchAllocator::Mark mark_{};
};

} // namespace duct::memory
