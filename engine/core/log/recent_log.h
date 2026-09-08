#pragma once

#include "engine/core/log/log_sinks.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace duct::log {

struct RecentEntry {
    std::uint64_t sequence = 0;
    OwnedEntry entry{};
};

struct RecentSnapshot {
    std::vector<RecentEntry> entries{};
    std::size_t capacity = 0;
    std::uint64_t evictedEntryCount = 0;
    std::uint64_t nextSequence = 1;
};

struct RecentRevision {
    std::uint64_t value = 0;
};

struct RecentDelta {
    std::vector<RecentEntry> entries{};
    std::uint64_t firstSequence = 0;
    std::uint64_t nextSequence = 1;
    std::uint64_t evictedEntryCount = 0;
    std::size_t capacity = 0;
    bool resetRequired = false;
};

// Lock-free revision of the bounded recent-entry ring. Write, eviction, clear, and capacity
// change increment it. Callers skip delta copies when the value is unchanged.
[[nodiscard]] auto GetRecentRevision() noexcept -> RecentRevision;

// Copies entries with sequence > afterSequence. If the cursor is behind the live window
// (including afterSequence == 0), resetRequired is true and entries is the current window.
[[nodiscard]] auto ReadRecentDelta(std::uint64_t afterSequence) -> RecentDelta;

// Copies the current bounded window. Tests, benches, and explicit store reset use this copy.
// Incremental consumers use GetRecentRevision / ReadRecentDelta.
[[nodiscard]] auto SnapshotRecentEntries() -> RecentSnapshot;

} // namespace duct::log
