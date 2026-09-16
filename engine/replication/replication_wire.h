#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/networking/network_ids.h"
#include "engine/networking/packet_reader.h"
#include "engine/networking/packet_writer.h"

#include <cstddef>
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
[[nodiscard]] auto WriteHeader(networking::PacketWriter& writer, PacketKind kind) -> Result<void>;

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
[[nodiscard]] auto WriteSceneEntityId(networking::PacketWriter& writer, core::SceneEntityId id)
    -> Result<void>;
[[nodiscard]] auto ReadSceneEntityId(networking::PacketReader& reader)
    -> Result<core::SceneEntityId>;

// ── Shared packet validation ──
//
// The checks every replication packet kind needs are expressed once here, while
// the packet kind supplies its own wording and its own minimum wire width for
// one counted item. Error codes and messages are part of the wire-facing
// contract and stay byte-identical across packet kinds.

/// Encode-side guard: `count` must fit the u32 count field on the wire.
[[nodiscard]] auto CheckCountFitsU32(std::size_t count, const char* what) -> Result<void>;

/// Decode-side guard: `count` items that are each at least `minWireBytes` wide
/// must fit in the reader's remaining bytes, so a malformed count is rejected
/// before any reserve or per-item read. `minWireBytes` stays at the packet-kind
/// layer because it is a property of the counted item, not of this helper.
[[nodiscard]] auto ValidateCountFitsRemaining(networking::PacketReader& reader, std::uint32_t count,
                                              std::size_t minWireBytes, const char* what)
    -> Result<void>;

/// Decode-side guard: a packet may never exceed networking::kMaxPacketBytes.
[[nodiscard]] auto ValidatePacketSize(std::size_t size, const char* what) -> Result<void>;

/// Decode-side guard: a valid packet is consumed exactly — trailing bytes are
/// rejected instead of silently ignored.
[[nodiscard]] auto ValidateAtEnd(const networking::PacketReader& reader, const char* what)
    -> Result<void>;

} // namespace duct::replication
