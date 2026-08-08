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

// Returns an owned, sequence-stable snapshot of the logger's bounded recent-entry history.
// Eviction is a presentation-history policy and is reported separately from sink failures.
[[nodiscard]] auto SnapshotRecentLogEntries() -> RecentLogSnapshot;

} // namespace duct::log
