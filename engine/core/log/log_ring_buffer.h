#pragma once

#include "engine/core/error/result.h"
#include "engine/core/log/log_sinks.h"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace duct::log {

class LogRingBuffer {
  public:
    explicit LogRingBuffer(std::size_t capacity);

    [[nodiscard]] Result<void> Push(const LogEntry& entry);
    [[nodiscard]] std::vector<OwnedLogEntry> Snapshot() const;
    [[nodiscard]] std::size_t Size() const;
    [[nodiscard]] std::size_t Capacity() const noexcept { return capacity_; }
    [[nodiscard]] std::uint64_t LostCount() const;
    void Clear();

  private:
    std::size_t capacity_ = 0;
    std::size_t start_ = 0;
    std::vector<OwnedLogEntry> entries_;
    std::uint64_t lostCount_ = 0;
    mutable std::mutex mutex_;
};

} // namespace duct::log
