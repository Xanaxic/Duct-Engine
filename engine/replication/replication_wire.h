#pragma once

#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/error/result.h"
#include "engine/networking/network_ids.h"
#include "engine/networking/packet_reader.h"
#include "engine/networking/packet_writer.h"

#include <cstdint>

namespace duct::replication {

/// Replication packet kind written as the first byte of every replication
/// packet. Unknown values are rejected during header decode.
enum class PacketKind : std::uint8_t {
    Announce = 1,
    Snapshot = 2,
};

inline constexpr std::uint16_t kReplicationWireVersion = 1;

/// Write the shared replication header:
/// `u8 packetKind`, `u16 replicationWireVersion`.
[[nodiscard]] auto WriteHeader(networking::PacketWriter& writer, PacketKind kind)
    -> Result<void>;

/// Read and validate the shared replication header.
[[nodiscard]] auto ReadHeader(networking::PacketReader& reader) -> Result<PacketKind>;

/// Write a NetworkEntityId as its explicit little-endian u32 value.
[[nodiscard]] auto WriteNetworkEntityId(networking::PacketWriter& writer,
                                        networking::NetworkEntityId id) -> Result<void>;
[[nodiscard]] auto ReadNetworkEntityId(networking::PacketReader& reader)
    -> Result<networking::NetworkEntityId>;

/// Write a SceneEntityId as `u64 hi`, then `u64 lo`.
///
/// IDs are never raw-memcopied: the wire layout is independent of host struct
/// padding and byte order.
[[nodiscard]] auto WriteSceneEntityId(networking::PacketWriter& writer,
                                      core::SceneEntityId id) -> Result<void>;
[[nodiscard]] auto ReadSceneEntityId(networking::PacketReader& reader)
    -> Result<core::SceneEntityId>;

} // namespace duct::replication
