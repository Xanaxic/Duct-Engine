#pragma once

#include "engine/core/error/result.h"
#include "engine/core/log/log_sinks.h"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace duct::log {

/// Bounded ring of owned log entries used by log unit tests and benchmarks to
/// exercise ownership, eviction, and lost counts. It is not part of the product
/// sink path; product history is owned by recent_log.h.
class RingBuffer {
  public:
    explicit RingBuffer(std::size_t capacity);

    [[nodiscard]] Result<void> Push(const Entry& entry);
    [[nodiscard]] std::vector<OwnedEntry> Snapshot() const;
    [[nodiscard]] std::size_t Size() const;
    [[nodiscard]] std::size_t Capacity() const noexcept { return capacity_; }
    [[nodiscard]] std::uint64_t LostCount() const;
    void Clear();

  private:
    std::size_t capacity_ = 0;
    std::size_t start_ = 0;
    std::vector<OwnedEntry> entries_;
    std::uint64_t lostCount_ = 0;
    mutable std::mutex mutex_;
};

} // namespace duct::log
