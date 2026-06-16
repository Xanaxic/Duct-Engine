#pragma once

#include "engine/core/error/result.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/networking/packet_reader.h"
#include "engine/networking/packet_writer.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace duct::replication {

/// Return the fixed wire byte width for a replicated property type.
///
/// Only the property kinds explicitly supported by the replication pilot are
/// accepted. Unsupported types fail during schema construction rather than being
/// silently skipped.
[[nodiscard]] auto GetReplicationWireSize(core::PropertyType type) -> Result<std::uint32_t>;

/// Encode one reflected property value from local storage bytes into the
/// little-endian replication wire stream.
[[nodiscard]] auto EncodeReplicatedValue(networking::PacketWriter& writer,
                                         core::PropertyType type,
                                         std::span<const std::byte> storage) -> Result<void>;

/// Decode one reflected property value from the wire into a local storage buffer
/// suitable for PropertyInfo::SetRawValue.
[[nodiscard]] auto DecodeReplicatedValue(networking::PacketReader& reader,
                                         core::PropertyType type,
                                         std::size_t storageSize)
    -> Result<std::vector<std::byte>>;

} // namespace duct::replication
