#include "engine/replication/replication_wire.h"

#include <string>

namespace duct::replication {

auto WriteHeader(networking::PacketWriter& writer, PacketKind kind) -> Result<void> {
    if (auto result = writer.WriteU8(static_cast<std::uint8_t>(kind)); result.IsErr()) {
        return result;
    }
    return writer.WriteU16(kReplicationWireVersion);
}

auto ReadHeader(networking::PacketReader& reader) -> Result<PacketKind> {
    auto kindResult = reader.ReadU8();
    if (kindResult.IsErr()) {
        return Result<PacketKind>::Err(kindResult.GetError(),
                                       std::string(kindResult.GetMessage()));
    }
    auto versionResult = reader.ReadU16();
    if (versionResult.IsErr()) {
        return Result<PacketKind>::Err(versionResult.GetError(),
                                       std::string(versionResult.GetMessage()));
    }
    if (versionResult.Unwrap() != kReplicationWireVersion) {
        return Result<PacketKind>::Err(ErrorCode::InvalidData,
                                       "Replication wire version mismatch");
    }

    switch (static_cast<PacketKind>(kindResult.Unwrap())) {
    case PacketKind::Announce:
        return Result<PacketKind>::Ok(PacketKind::Announce);
    case PacketKind::Snapshot:
        return Result<PacketKind>::Ok(PacketKind::Snapshot);
    default:
        return Result<PacketKind>::Err(ErrorCode::InvalidData,
                                       "Unknown replication packet kind");
    }
}

auto WriteNetworkEntityId(networking::PacketWriter& writer,
                          networking::NetworkEntityId id) -> Result<void> {
    return writer.WriteU32(id.Value());
}

auto ReadNetworkEntityId(networking::PacketReader& reader)
    -> Result<networking::NetworkEntityId> {
    auto valueResult = reader.ReadU32();
    if (valueResult.IsErr()) {
        return Result<networking::NetworkEntityId>::Err(
            valueResult.GetError(), std::string(valueResult.GetMessage()));
    }
    const networking::NetworkEntityId id{valueResult.Unwrap()};
    if (id == networking::kInvalidNetworkEntityId) {
        return Result<networking::NetworkEntityId>::Err(
            ErrorCode::InvalidData, "NetworkEntityId 0 is reserved as invalid on the wire");
    }
    return Result<networking::NetworkEntityId>::Ok(id);
}

auto WriteSceneEntityId(networking::PacketWriter& writer,
                        core::SceneEntityId id) -> Result<void> {
    if (auto result = writer.WriteU64(id.hi); result.IsErr()) {
        return result;
    }
    return writer.WriteU64(id.lo);
}

auto ReadSceneEntityId(networking::PacketReader& reader) -> Result<core::SceneEntityId> {
    auto hiResult = reader.ReadU64();
    if (hiResult.IsErr()) {
        return Result<core::SceneEntityId>::Err(hiResult.GetError(),
                                                std::string(hiResult.GetMessage()));
    }
    auto loResult = reader.ReadU64();
    if (loResult.IsErr()) {
        return Result<core::SceneEntityId>::Err(loResult.GetError(),
                                                std::string(loResult.GetMessage()));
    }
    return Result<core::SceneEntityId>::Ok(core::SceneEntityId{hiResult.Unwrap(),
                                                               loResult.Unwrap()});
}

} // namespace duct::replication
