#include "engine/replication/announce.h"

#include "engine/replication/replication_wire.h"

#include <limits>
#include <string>
#include <vector>

namespace duct::replication {

namespace {

constexpr std::uint32_t kAnnounceEntryWireBytes = 20;

struct ResolvedAnnounceEntry {
    networking::NetworkEntityId networkId;
    ecs::EntityHandle entity;
};

[[nodiscard]] auto ValidateEntryCount(networking::PacketReader& reader,
                                       std::uint32_t count) -> Result<void> {
    if (count > reader.Remaining() / kAnnounceEntryWireBytes) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Announce entry count exceeds packet payload");
    }
    return Result<void>::Ok();
}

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

auto EncodeAnnounce(std::span<const AnnounceEntry> entries)
    -> Result<std::vector<std::byte>> {
    if (entries.size() > std::numeric_limits<std::uint32_t>::max()) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Announce entry count exceeds u32");
    }

    networking::PacketWriter writer;
    if (auto result = WriteHeader(writer, PacketKind::Announce); result.IsErr()) {
        return Result<std::vector<std::byte>>::Err(result.GetError(),
                                                   std::string(result.GetMessage()));
    }
    if (auto result = writer.WriteU32(static_cast<std::uint32_t>(entries.size()));
        result.IsErr()) {
        return Result<std::vector<std::byte>>::Err(result.GetError(),
                                                   std::string(result.GetMessage()));
    }
    for (const auto& entry : entries) {
        if (auto result = WriteNetworkEntityId(writer, entry.networkId); result.IsErr()) {
            return Result<std::vector<std::byte>>::Err(result.GetError(),
                                                       std::string(result.GetMessage()));
        }
        if (auto result = WriteSceneEntityId(writer, entry.sceneId); result.IsErr()) {
            return Result<std::vector<std::byte>>::Err(result.GetError(),
                                                       std::string(result.GetMessage()));
        }
    }

    auto bytes = writer.Bytes();
    return Result<std::vector<std::byte>>::Ok(std::vector<std::byte>{bytes.begin(), bytes.end()});
}

auto DecodeAnnounce(std::span<const std::byte> bytes) -> Result<std::vector<AnnounceEntry>> {
    if (bytes.size() > networking::kMaxPacketBytes) {
        return Result<std::vector<AnnounceEntry>>::Err(ErrorCode::InvalidData,
                                                       "Announce packet exceeds maximum size");
    }

    networking::PacketReader reader(bytes);
    auto kindResult = ReadHeader(reader);
    if (kindResult.IsErr()) {
        return Result<std::vector<AnnounceEntry>>::Err(kindResult.GetError(),
                                                       std::string(kindResult.GetMessage()));
    }
    if (kindResult.Unwrap() != PacketKind::Announce) {
        return Result<std::vector<AnnounceEntry>>::Err(ErrorCode::InvalidData,
                                                       "Expected announce packet");
    }

    auto countResult = reader.ReadU32();
    if (countResult.IsErr()) {
        return Result<std::vector<AnnounceEntry>>::Err(countResult.GetError(),
                                                       std::string(countResult.GetMessage()));
    }

    auto count = countResult.Unwrap();
    auto countValidation = ValidateEntryCount(reader, count);
    if (countValidation.IsErr()) {
        return Result<std::vector<AnnounceEntry>>::Err(
            countValidation.GetError(), std::string(countValidation.GetMessage()));
    }

    std::vector<AnnounceEntry> entries;
    entries.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        auto networkId = ReadNetworkEntityId(reader);
        if (networkId.IsErr()) {
            return Result<std::vector<AnnounceEntry>>::Err(
                networkId.GetError(), std::string(networkId.GetMessage()));
        }
        auto sceneId = ReadSceneEntityId(reader);
        if (sceneId.IsErr()) {
            return Result<std::vector<AnnounceEntry>>::Err(
                sceneId.GetError(), std::string(sceneId.GetMessage()));
        }
        entries.push_back(AnnounceEntry{.networkId = networkId.Unwrap(),
                                        .sceneId = sceneId.Unwrap()});
    }

    if (!reader.AtEnd()) {
        return Result<std::vector<AnnounceEntry>>::Err(ErrorCode::InvalidData,
                                                       "Announce packet has trailing bytes");
    }
    return Result<std::vector<AnnounceEntry>>::Ok(std::move(entries));
}

auto ApplyAnnounce(std::span<const std::byte> bytes,
                   scene::SceneWorld& clientSceneWorld,
                   ReplicationIdMap& idMap) -> Result<void> {
    auto entriesResult = DecodeAnnounce(bytes);
    if (entriesResult.IsErr()) {
        return Result<void>::Err(entriesResult.GetError(),
                                 std::string(entriesResult.GetMessage()));
    }

    std::vector<ResolvedAnnounceEntry> resolvedEntries;
    resolvedEntries.reserve(entriesResult.Unwrap().size());

    for (const auto& entry : entriesResult.Unwrap()) {
        auto entity = clientSceneWorld.FindBySceneId(entry.sceneId);
        if (!entity.has_value()) {
            return Result<void>::Err(ErrorCode::EntityNotFound,
                                     "Announce SceneEntityId not found in client scene");
        }

        if (idMap.Contains(entry.networkId) || idMap.Resolve(*entity).IsOk() ||
            ContainsStagedMapping(resolvedEntries, entry.networkId, *entity)) {
            return Result<void>::Err(ErrorCode::AlreadyExists,
                                     "Announce mapping already exists");
        }
        resolvedEntries.push_back(ResolvedAnnounceEntry{.networkId = entry.networkId,
                                                        .entity = *entity});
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
