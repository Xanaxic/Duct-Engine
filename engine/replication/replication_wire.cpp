#include "engine/replication/replication_wire.h"

#include <limits>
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
        return Result<PacketKind>::Err(std::move(kindResult).TakeError());
    }
    auto versionResult = reader.ReadU16();
    if (versionResult.IsErr()) {
        return Result<PacketKind>::Err(std::move(versionResult).TakeError());
    }
    if (versionResult.Unwrap() != kReplicationWireVersion) {
        return Result<PacketKind>::Err(ErrorCode::InvalidData, "Replication wire version mismatch",
                                       duct::ErrorSubsystem::Networking);
    }

    switch (static_cast<PacketKind>(kindResult.Unwrap())) {
    case PacketKind::Announce:
        return Result<PacketKind>::Ok(PacketKind::Announce);
    case PacketKind::Snapshot:
        return Result<PacketKind>::Ok(PacketKind::Snapshot);
    default:
        return Result<PacketKind>::Err(ErrorCode::InvalidData, "Unknown replication packet kind",
                                       duct::ErrorSubsystem::Networking);
    }
}

auto WriteNetworkEntityId(networking::PacketWriter& writer, networking::NetworkEntityId id)
    -> Result<void> {
    return writer.WriteU32(id.Value());
}

auto ReadNetworkEntityId(networking::PacketReader& reader) -> Result<networking::NetworkEntityId> {
    auto valueResult = reader.ReadU32();
    if (valueResult.IsErr()) {
        return Result<networking::NetworkEntityId>::Err(std::move(valueResult).TakeError());
    }
    const networking::NetworkEntityId id{valueResult.Unwrap()};
    if (id == networking::kInvalidNetworkEntityId) {
        return Result<networking::NetworkEntityId>::Err(
            ErrorCode::InvalidData, "NetworkEntityId 0 is reserved as invalid on the wire",
            duct::ErrorSubsystem::Networking);
    }
    return Result<networking::NetworkEntityId>::Ok(id);
}

auto WriteSceneEntityId(networking::PacketWriter& writer, core::SceneEntityId id) -> Result<void> {
    if (auto result = writer.WriteU64(id.hi); result.IsErr()) {
        return result;
    }
    return writer.WriteU64(id.lo);
}

auto ReadSceneEntityId(networking::PacketReader& reader) -> Result<core::SceneEntityId> {
    auto hiResult = reader.ReadU64();
    if (hiResult.IsErr()) {
        return Result<core::SceneEntityId>::Err(std::move(hiResult).TakeError());
    }
    auto loResult = reader.ReadU64();
    if (loResult.IsErr()) {
        return Result<core::SceneEntityId>::Err(std::move(loResult).TakeError());
    }
    return Result<core::SceneEntityId>::Ok(
        core::SceneEntityId{hiResult.Unwrap(), loResult.Unwrap()});
}

auto CheckCountFitsU32(std::size_t count, const char* what) -> Result<void> {
    if (count > std::numeric_limits<std::uint32_t>::max()) {
        return Result<void>::Err(ErrorCode::InvalidData, std::string{what} + " count exceeds u32",
                                 duct::ErrorSubsystem::Networking);
    }
    return Result<void>::Ok();
}

auto ValidateCountFitsRemaining(networking::PacketReader& reader, std::uint32_t count,
                                std::size_t minWireBytes, const char* what) -> Result<void> {
    if (minWireBytes == 0 || count > reader.Remaining() / minWireBytes) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string{what} + " count exceeds packet payload",
                                 duct::ErrorSubsystem::Networking);
    }
    return Result<void>::Ok();
}

auto ValidatePacketSize(std::size_t size, const char* what) -> Result<void> {
    if (size > networking::kMaxPacketBytes) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string{what} + " exceeds maximum size",
                                 duct::ErrorSubsystem::Networking);
    }
    return Result<void>::Ok();
}

auto ValidateAtEnd(const networking::PacketReader& reader, const char* what) -> Result<void> {
    if (!reader.AtEnd()) {
        return Result<void>::Err(ErrorCode::InvalidData, std::string{what} + " has trailing bytes",
                                 duct::ErrorSubsystem::Networking);
    }
    return Result<void>::Ok();
}

} // namespace duct::replication
