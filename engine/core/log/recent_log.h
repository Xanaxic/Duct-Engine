#pragma once

#include "engine/core/log/log_sinks.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace duct::log {

struct RecentLogEntry {
    std::uint64_t sequence = 0;
    OwnedLogEntry entry{};
};

struct RecentLogSnapshot {
    std::vector<RecentLogEntry> entries{};
    std::size_t capacity = 0;
    std::uint64_t evictedEntryCount = 0;
    std::uint64_t nextSequence = 1;
};

struct RecentLogRevision {
    std::uint64_t value = 0;
};

struct RecentLogDelta {
    std::vector<RecentLogEntry> entries{};
    std::uint64_t firstSequence = 0;
    std::uint64_t nextSequence = 1;
    std::uint64_t evictedEntryCount = 0;
    std::size_t capacity = 0;
    bool resetRequired = false;
};

// Lock-free revision of the bounded recent-entry ring. Write, eviction, clear, and capacity
// change increment it. Callers skip delta copies when the value is unchanged.
[[nodiscard]] auto QueryRecentLogRevision() noexcept -> RecentLogRevision;

// Copies entries with sequence > afterSequence. If the cursor is behind the live window
// (including afterSequence == 0), resetRequired is true and entries is the current window.
[[nodiscard]] auto ReadRecentLogDelta(std::uint64_t afterSequence) -> RecentLogDelta;

// Returns an owned, sequence-stable snapshot of the logger's bounded recent-entry history.
// Eviction is a presentation-history policy and is reported separately from sink failures.
// Product frame presentation must use QueryRecentLogRevision / ReadRecentLogDelta instead.
[[nodiscard]] auto SnapshotRecentLogEntries() -> RecentLogSnapshot;

} // namespace duct::log
