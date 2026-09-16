#include "engine/replication/announce.h"

#include "engine/core/error/result_macros.h"
#include "engine/replication/replication_wire.h"

#include <vector>

namespace duct::replication {

namespace {

// One announce entry is (NetworkEntityId u32, SceneEntityId u64+u64).
constexpr std::uint32_t kAnnounceEntryWireBytes = 20;

struct ResolvedAnnounceEntry {
    networking::NetworkEntityId networkId;
    ecs::EntityHandle entity;
};

[[nodiscard]] auto ContainsStagedMapping(std::span<const ResolvedAnnounceEntry> entries,
                                         networking::NetworkEntityId networkId,
                                         ecs::EntityHandle entity) -> bool {
    for (const auto& entry : entries) {
        if (entry.networkId == networkId || entry.entity == entity) {
            return true;
        }
    }
    return false;
}

} // namespace

auto EncodeAnnounce(std::span<const AnnounceEntry> entries) -> Result<std::vector<std::byte>> {
    if (auto countCheck = CheckCountFitsU32(entries.size(), "Announce entry"); countCheck.IsErr()) {
        return Result<std::vector<std::byte>>::Err(std::move(countCheck).TakeError());
    }

    networking::PacketWriter writer;
    if (auto result = WriteHeader(writer, PacketKind::Announce); result.IsErr()) {
        return Result<std::vector<std::byte>>::Err(std::move(result).TakeError());
    }
    if (auto result = writer.WriteU32(static_cast<std::uint32_t>(entries.size())); result.IsErr()) {
        return Result<std::vector<std::byte>>::Err(std::move(result).TakeError());
    }
    for (const auto& entry : entries) {
        if (auto result = WriteNetworkEntityId(writer, entry.networkId); result.IsErr()) {
            return Result<std::vector<std::byte>>::Err(std::move(result).TakeError());
        }
        if (auto result = WriteSceneEntityId(writer, entry.sceneId); result.IsErr()) {
            return Result<std::vector<std::byte>>::Err(std::move(result).TakeError());
        }
    }

    auto bytes = writer.Bytes();
    return Result<std::vector<std::byte>>::Ok(std::vector<std::byte>{bytes.begin(), bytes.end()});
}

auto DecodeAnnounce(std::span<const std::byte> bytes) -> Result<std::vector<AnnounceEntry>> {
    if (auto sizeCheck = ValidatePacketSize(bytes.size(), "Announce packet"); sizeCheck.IsErr()) {
        return Result<std::vector<AnnounceEntry>>::Err(std::move(sizeCheck).TakeError());
    }

    networking::PacketReader reader(bytes);
    auto kindResult = ReadHeader(reader);
    if (kindResult.IsErr()) {
        return Result<std::vector<AnnounceEntry>>::Err(std::move(kindResult).TakeError());
    }
    if (kindResult.Unwrap() != PacketKind::Announce) {
        return Result<std::vector<AnnounceEntry>>::Err(
            ErrorCode::InvalidData, "Expected announce packet", duct::ErrorSubsystem::Networking);
    }

    auto countResult = reader.ReadU32();
    if (countResult.IsErr()) {
        return Result<std::vector<AnnounceEntry>>::Err(std::move(countResult).TakeError());
    }

    auto count = countResult.Unwrap();
    DUCT_TRY(ValidateCountFitsRemaining(reader, count, kAnnounceEntryWireBytes, "Announce entry"));

    std::vector<AnnounceEntry> entries;
    entries.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        auto networkId = ReadNetworkEntityId(reader);
        if (networkId.IsErr()) {
            return Result<std::vector<AnnounceEntry>>::Err(std::move(networkId).TakeError());
        }
        auto sceneId = ReadSceneEntityId(reader);
        if (sceneId.IsErr()) {
            return Result<std::vector<AnnounceEntry>>::Err(std::move(sceneId).TakeError());
        }
        entries.push_back(
            AnnounceEntry{.networkId = networkId.Unwrap(), .sceneId = sceneId.Unwrap()});
    }

    if (auto endCheck = ValidateAtEnd(reader, "Announce packet"); endCheck.IsErr()) {
        return Result<std::vector<AnnounceEntry>>::Err(std::move(endCheck).TakeError());
    }
    return Result<std::vector<AnnounceEntry>>::Ok(std::move(entries));
}

auto ApplyAnnounce(std::span<const std::byte> bytes, scene::World& clientSceneWorld, IdMap& idMap)
    -> Result<void> {
    auto entriesResult = DecodeAnnounce(bytes);
    if (entriesResult.IsErr()) {
        return Result<void>::Err(std::move(entriesResult).TakeError());
    }

    std::vector<ResolvedAnnounceEntry> resolvedEntries;
    resolvedEntries.reserve(entriesResult.Unwrap().size());

    for (const auto& entry : entriesResult.Unwrap()) {
        auto entity = clientSceneWorld.FindBySceneId(entry.sceneId);
        if (!entity.has_value()) {
            return Result<void>::Err(ErrorCode::EntityNotFound,
                                     "Announce SceneEntityId not found in client scene",
                                     duct::ErrorSubsystem::Networking);
        }

        if (idMap.Contains(entry.networkId) || idMap.Resolve(*entity).IsOk() ||
            ContainsStagedMapping(resolvedEntries, entry.networkId, *entity)) {
            return Result<void>::Err(ErrorCode::AlreadyExists, "Announce mapping already exists",
                                     duct::ErrorSubsystem::Networking);
        }
        resolvedEntries.push_back(
            ResolvedAnnounceEntry{.networkId = entry.networkId, .entity = *entity});
    }

    for (const auto& entry : resolvedEntries) {
        auto insertResult = idMap.Insert(entry.networkId, entry.entity);
        if (insertResult.IsErr()) {
            return insertResult;
        }
    }
    return Result<void>::Ok();
}

} // namespace duct::replication
