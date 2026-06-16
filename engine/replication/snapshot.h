#pragma once

#include "engine/core/error/result.h"
#include "engine/networking/network_ids.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace duct::replication {

struct SnapshotComponentPayload {
    std::uint64_t typeHash = 0;
    std::uint64_t schemaHash = 0;
    std::vector<std::byte> payload;
};

struct SnapshotEntityPayload {
    networking::NetworkEntityId networkId;
    std::vector<SnapshotComponentPayload> components;
};

struct SnapshotPayload {
    networking::NetworkTick tick;
    std::vector<SnapshotEntityPayload> entities;
};

/// Encode a snapshot envelope:
/// Header(Snapshot), u64 tick, u32 entityCount, then entity/component blocks.
[[nodiscard]] auto EncodeSnapshot(const SnapshotPayload& snapshot)
    -> Result<std::vector<std::byte>>;

[[nodiscard]] auto DecodeSnapshot(std::span<const std::byte> bytes)
    -> Result<SnapshotPayload>;

} // namespace duct::replication
