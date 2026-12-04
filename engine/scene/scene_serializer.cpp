#include "scene_serializer.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/hash/crc32.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/name_tag.h"
#include "engine/scene/components/ocean.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/scene_unknown_component_store.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/serialization/scene_component_persistence.h"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <functional>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::scene {

namespace {

// Persistent scene format is little-endian by invariant (PC-only: Windows/Linux
// both little-endian). All multi-byte fields are written with explicit shifts so
// the on-disk bytes are endian-agnostic, and this guard documents the contract.
static_assert(std::endian::native == std::endian::little,
              "Duct scene format requires a little-endian host");

constexpr std::uint32_t kSceneMagic = 0x304E4353; // "SCN0" little-endian
constexpr std::uint32_t kSceneVersionWithoutLightmap = 6;
constexpr std::uint32_t kSceneVersionWithLightmap = 7;
constexpr std::uint32_t kSceneVersionWithLightmapSettings = 8;
constexpr std::uint32_t kSceneVersionWithLightmapQuality = 9;
constexpr std::uint32_t kSceneVersionWithGroups = 10;

// The metadata envelope carries only Hierarchy / Name / Tag; component
// presence lives in the record stream.
constexpr std::uint8_t kFlagHasParent = 1 << 0;
constexpr std::uint8_t kFlagHasName = 1 << 1;
constexpr std::uint8_t kFlagHasTag = 1 << 2;
constexpr std::uint8_t kKnownMetadataFlags = kFlagHasParent | kFlagHasName | kFlagHasTag;

constexpr std::size_t kSceneEntityIdSerializedSize = sizeof(std::uint64_t) * 2;

void AppendU32(std::vector<std::byte>& data, std::uint32_t value) {
    data.push_back(static_cast<std::byte>(value & 0xFF));
    data.push_back(static_cast<std::byte>((value >> 8) & 0xFF));
    data.push_back(static_cast<std::byte>((value >> 16) & 0xFF));
    data.push_back(static_cast<std::byte>((value >> 24) & 0xFF));
}

void AppendU8(std::vector<std::byte>& data, std::uint8_t value) {
    data.push_back(static_cast<std::byte>(value));
}

void AppendU64(std::vector<std::byte>& data, std::uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8) {
        data.push_back(static_cast<std::byte>((value >> shift) & 0xFFULL));
    }
}

void AppendSceneEntityId(std::vector<std::byte>& data, duct::core::SceneEntityId id) {
    AppendU64(data, id.hi);
    AppendU64(data, id.lo);
}

auto AppendString(std::vector<std::byte>& data, std::string_view value) -> duct::Result<void> {
    if (value.size() > std::numeric_limits<std::uint32_t>::max()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Scene metadata string too large for scene save",
                                       duct::ErrorSubsystem::Application);
    }

    auto length = static_cast<std::uint32_t>(value.size());
    AppendU32(data, length);
    auto bytes = std::as_bytes(std::span<const char>(value.data(), value.size()));
    data.insert(data.end(), bytes.begin(), bytes.end());
    return duct::Result<void>::Ok();
}

auto ReadU32(std::span<const std::byte> data, std::size_t& offset) -> duct::Result<std::uint32_t> {
    if (offset + sizeof(std::uint32_t) > data.size()) {
        return duct::Result<std::uint32_t>::Err(duct::ErrorCode::InvalidData,
                                                "Scene data ended while reading u32",
                                                duct::ErrorSubsystem::Serialization);
    }
    std::uint32_t value = static_cast<std::uint32_t>(data[offset]) |
                          (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
                          (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
                          (static_cast<std::uint32_t>(data[offset + 3]) << 24);
    offset += sizeof(std::uint32_t);
    return duct::Result<std::uint32_t>::Ok(value);
}

auto ReadU8(std::span<const std::byte> data, std::size_t& offset) -> duct::Result<std::uint8_t> {
    if (offset >= data.size()) {
        return duct::Result<std::uint8_t>::Err(duct::ErrorCode::InvalidData,
                                               "Scene data ended while reading u8",
                                               duct::ErrorSubsystem::Serialization);
    }
    return duct::Result<std::uint8_t>::Ok(static_cast<std::uint8_t>(data[offset++]));
}

auto ReadU64(std::span<const std::byte> data, std::size_t& offset) -> duct::Result<std::uint64_t> {
    if (offset + sizeof(std::uint64_t) > data.size()) {
        return duct::Result<std::uint64_t>::Err(duct::ErrorCode::InvalidData,
                                                "Scene data ended while reading u64",
                                                duct::ErrorSubsystem::Serialization);
    }
    std::uint64_t value = 0;
    for (int i = 0; i < 8; ++i) {
        value |= static_cast<std::uint64_t>(data[offset + static_cast<std::size_t>(i)]) << (i * 8);
    }
    offset += sizeof(std::uint64_t);
    return duct::Result<std::uint64_t>::Ok(value);
}

auto ReadSceneEntityId(std::span<const std::byte> data, std::size_t& offset)
    -> duct::Result<duct::core::SceneEntityId> {
    auto hiRes = ReadU64(data, offset);
    if (hiRes.IsErr()) {
        return duct::Result<duct::core::SceneEntityId>::Err(std::move(hiRes).TakeError());
    }
    auto loRes = ReadU64(data, offset);
    if (loRes.IsErr()) {
        return duct::Result<duct::core::SceneEntityId>::Err(std::move(loRes).TakeError());
    }
    return duct::Result<duct::core::SceneEntityId>::Ok(
        duct::core::SceneEntityId{hiRes.Unwrap(), loRes.Unwrap()});
}

auto ReadString(std::span<const std::byte> data, std::size_t& offset) -> duct::Result<std::string> {
    auto lengthResult = ReadU32(data, offset);
    if (lengthResult.IsErr()) {
        return duct::Result<std::string>::Err(std::move(lengthResult).TakeError());
    }
    auto length = lengthResult.Unwrap();
    if (offset + length > data.size()) {
        return duct::Result<std::string>::Err(duct::ErrorCode::InvalidData,
                                              "Scene string extends beyond data",
                                              duct::ErrorSubsystem::Serialization);
    }
    std::string value(reinterpret_cast<const char*>(data.data() + offset), length);
    offset += length;
    return duct::Result<std::string>::Ok(std::move(value));
}

struct EntitySaveRecord {
    duct::ecs::EntityHandle entity{};
    duct::core::SceneEntityId sceneId{};
    duct::ecs::EntityHandle parent{};
    duct::core::SceneEntityId parentSceneId{};
    std::string name{};
    std::string tag{};
    bool hasParent = false;
    bool hasName = false;
    bool hasTag = false;
};

struct EntityMetadata {
    duct::core::SceneEntityId parentSceneId{};
    std::string name{};
    std::string tag{};
    bool hasParent = false;
    bool hasName = false;
    bool hasTag = false;
};

struct EntityTable {
    std::vector<core::SceneEntityId> ids;
    std::vector<EntityMetadata> metadata;
    std::unordered_map<core::SceneEntityId, std::uint32_t, core::SceneEntityIdHash> indices;
    core::AssetId bakedLightmapAssetId;
    LightmapBakeSettings lightmapSettings;
    std::uint32_t version;
};

auto ReadEntityTable(std::span<const std::byte> data, std::size_t& offset) -> Result<EntityTable> {
    if (data.size() < 16) {
        return Result<EntityTable>::Err(duct::ErrorCode::InvalidData,
                                        "Data too small for scene header",
                                        duct::ErrorSubsystem::Serialization);
    }

    auto magicRes = ReadU32(data, offset);
    if (magicRes.IsErr()) {
        return Result<EntityTable>::Err(std::move(magicRes).TakeError());
    }
    if (magicRes.Unwrap() != kSceneMagic) {
        return Result<EntityTable>::Err(duct::ErrorCode::InvalidData, "Invalid scene magic",
                                        duct::ErrorSubsystem::Serialization);
    }

    auto versionRes = ReadU32(data, offset);
    if (versionRes.IsErr()) {
        return Result<EntityTable>::Err(std::move(versionRes).TakeError());
    }
    auto version = versionRes.Unwrap();
    if (version < kSceneVersionWithoutLightmap || version > kSceneFormatVersion) {
        return Result<EntityTable>::Err(duct::ErrorCode::SchemaVersionMismatch,
                                        "Scene data does not match the current schema version",
                                        duct::ErrorSubsystem::Serialization);
    }

    auto entityCountRes = ReadU32(data, offset);
    if (entityCountRes.IsErr()) {
        return Result<EntityTable>::Err(std::move(entityCountRes).TakeError());
    }
    const auto entityCount = entityCountRes.Unwrap();
    core::AssetId bakedLightmapAssetId{};
    if (version >= kSceneVersionWithLightmap) {
        DUCT_TRY_ASSIGN(bakedLightmapAssetId.hi, ReadU64(data, offset));
        DUCT_TRY_ASSIGN(bakedLightmapAssetId.lo, ReadU64(data, offset));
    }
    LightmapBakeSettings lightmapSettings;
    if (version >= kSceneVersionWithLightmapSettings) {
        DUCT_TRY_ASSIGN(const auto density, ReadU32(data, offset));
        lightmapSettings.texelsPerMeter = std::bit_cast<float>(density);
        DUCT_TRY_ASSIGN(lightmapSettings.preferredPageEdge, ReadU32(data, offset));
        if (version >= kSceneVersionWithLightmapQuality) {
            DUCT_TRY_ASSIGN(const auto quality, ReadU32(data, offset));
            lightmapSettings.quality = static_cast<LightmapQuality>(quality);
        }
        DUCT_TRY(ValidateLightmapBakeSettings(lightmapSettings));
    }

    // Validate the full table range before reserving storage so malformed
    // counts fail with Result errors instead of allocator failures.
    const std::size_t remainingIdTableBytes = data.size() - offset;
    if (static_cast<std::size_t>(entityCount) >
        remainingIdTableBytes / kSceneEntityIdSerializedSize) {
        return Result<EntityTable>::Err(duct::ErrorCode::InvalidData,
                                        "SceneEntityId table extends beyond data",
                                        duct::ErrorSubsystem::Serialization);
    }

    // Validate no null and no duplicate ids before touching the world.
    std::vector<duct::core::SceneEntityId> sceneIds;
    sceneIds.reserve(entityCount);
    std::unordered_map<duct::core::SceneEntityId, std::uint32_t, duct::core::SceneEntityIdHash>
        idToRecord;
    for (std::uint32_t i = 0; i < entityCount; ++i) {
        auto idRes = ReadSceneEntityId(data, offset);
        if (idRes.IsErr()) {
            return Result<EntityTable>::Err(std::move(idRes).TakeError());
        }
        auto id = idRes.Unwrap();
        if (id.IsNull()) {
            return Result<EntityTable>::Err(duct::ErrorCode::InvalidData,
                                            "Null SceneEntityId in scene id table",
                                            duct::ErrorSubsystem::Serialization);
        }
        if (!idToRecord.emplace(id, i).second) {
            return Result<EntityTable>::Err(duct::ErrorCode::InvalidData,
                                            "Duplicate SceneEntityId in scene id table",
                                            duct::ErrorSubsystem::Serialization);
        }
        sceneIds.push_back(id);
    }

    // Read the metadata envelope: per-entity flags + optional parent/name/tag.
    // The declared size must cover exactly this stream.
    auto metadataSizeRes = ReadU32(data, offset);
    if (metadataSizeRes.IsErr()) {
        return Result<EntityTable>::Err(std::move(metadataSizeRes).TakeError());
    }
    const auto metadataSize = metadataSizeRes.Unwrap();
    if (static_cast<std::uint64_t>(offset) + metadataSize > data.size()) {
        return Result<EntityTable>::Err(duct::ErrorCode::InvalidData,
                                        "Scene metadata section extends beyond data",
                                        duct::ErrorSubsystem::Serialization);
    }
    std::span<const std::byte> metadata(data.data() + offset, metadataSize);
    std::size_t metadataOffset = 0;
    std::vector<EntityMetadata> entityMetadata;
    entityMetadata.reserve(entityCount);
    for (std::uint32_t i = 0; i < entityCount; ++i) {
        EntityMetadata meta;
        auto flagsRes = ReadU8(metadata, metadataOffset);
        if (flagsRes.IsErr()) {
            return Result<EntityTable>::Err(std::move(flagsRes).TakeError());
        }
        const auto flags = flagsRes.Unwrap();
        if ((flags & static_cast<std::uint8_t>(~kKnownMetadataFlags)) != 0) {
            return Result<EntityTable>::Err(
                duct::ErrorCode::InvalidData,
                "Unknown scene metadata flags (the envelope is not a component extension point)",
                duct::ErrorSubsystem::Serialization);
        }
        meta.hasParent = (flags & kFlagHasParent) != 0;
        meta.hasName = (flags & kFlagHasName) != 0;
        meta.hasTag = (flags & kFlagHasTag) != 0;
        if (meta.hasParent) {
            auto parentRes = ReadSceneEntityId(metadata, metadataOffset);
            if (parentRes.IsErr()) {
                return Result<EntityTable>::Err(std::move(parentRes).TakeError());
            }
            meta.parentSceneId = parentRes.Unwrap();
            if (idToRecord.find(meta.parentSceneId) == idToRecord.end()) {
                return Result<EntityTable>::Err(duct::ErrorCode::InvalidData,
                                                "Parent SceneEntityId not found in scene",
                                                duct::ErrorSubsystem::Serialization);
            }
        }
        if (meta.hasName) {
            auto nameRes = ReadString(metadata, metadataOffset);
            if (nameRes.IsErr()) {
                return Result<EntityTable>::Err(std::move(nameRes).TakeError());
            }
            meta.name = std::move(nameRes).Unwrap();
        }
        if (meta.hasTag) {
            auto tagRes = ReadString(metadata, metadataOffset);
            if (tagRes.IsErr()) {
                return Result<EntityTable>::Err(std::move(tagRes).TakeError());
            }
            meta.tag = std::move(tagRes).Unwrap();
        }
        entityMetadata.push_back(std::move(meta));
    }
    if (metadataOffset != metadataSize) {
        return Result<EntityTable>::Err(duct::ErrorCode::InvalidData,
                                        "Scene metadata size does not match the declared envelope",
                                        duct::ErrorSubsystem::Serialization);
    }
    offset += metadataSize;

    return Result<EntityTable>::Ok({std::move(sceneIds), std::move(entityMetadata),
                                    std::move(idToRecord), bakedLightmapAssetId, lightmapSettings,
                                    version});
}

struct SceneGroups {
    std::vector<SceneLayer> layers{{.name = "Default"}};
    std::unordered_map<core::SceneEntityId, SceneLayerId, core::SceneEntityIdHash> assignments;
    std::vector<SelectionSet> sets;
};

auto InvalidGroups(std::string_view message) -> Error {
    return Error(ErrorCode::InvalidData, std::string{message}, ErrorSubsystem::Serialization);
}

template <typename Id>
auto ReadGroupId(std::span<const std::byte> data, std::size_t& offset) -> Result<Id> {
    DUCT_TRY_ASSIGN(auto hi, ReadU64(data, offset));
    DUCT_TRY_ASSIGN(auto lo, ReadU64(data, offset));
    return Result<Id>::Ok({hi, lo});
}

template <typename Id> void AppendGroupId(std::vector<std::byte>& data, Id id) {
    AppendU64(data, id.hi);
    AppendU64(data, id.lo);
}

auto ReadLayerFlags(std::span<const std::byte> data, std::size_t& offset, SceneLayer& layer)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto flags, ReadU8(data, offset));
    if ((flags & ~3U) != 0)
        return Result<void>::Err(InvalidGroups("Unknown scene layer flags"));
    layer.hidden = (flags & 1U) != 0;
    layer.locked = (flags & 2U) != 0;
    return Result<void>::Ok();
}

auto LayerFlags(const SceneLayer& layer) -> std::uint8_t {
    return static_cast<std::uint8_t>((layer.hidden ? 1 : 0) | (layer.locked ? 2 : 0));
}

auto ReadGroupName(std::span<const std::byte> data, std::size_t& offset) -> Result<std::string> {
    DUCT_TRY_ASSIGN(auto name, ReadString(data, offset));
    if (name.find_first_not_of(" \t\r\n\f\v") == std::string::npos)
        return Result<std::string>::Err(InvalidGroups("Scene group name is blank"));
    return Result<std::string>::Ok(std::move(name));
}

auto ReadGroups(std::span<const std::byte> data, std::size_t& offset, const EntityTable& table)
    -> Result<SceneGroups> {
    SceneGroups groups;
    DUCT_TRY(ReadLayerFlags(data, offset, groups.layers.front()));
    for (auto& channel : groups.layers.front().colorSrgb) {
        DUCT_TRY_ASSIGN(channel, ReadU8(data, offset));
    }
    std::unordered_set<SceneLayerId, SceneLayerIdHash> layerIds;
    DUCT_TRY_ASSIGN(auto layerCount, ReadU32(data, offset));
    for (std::uint32_t i = 0; i < layerCount; ++i) {
        SceneLayer layer;
        DUCT_TRY_ASSIGN(layer.id, ReadGroupId<SceneLayerId>(data, offset));
        if (layer.id.IsNull() || !layerIds.insert(layer.id).second)
            return Result<SceneGroups>::Err(InvalidGroups("Invalid or duplicate scene layer ID"));
        DUCT_TRY_ASSIGN(layer.name, ReadGroupName(data, offset));
        for (auto& channel : layer.colorSrgb) {
            DUCT_TRY_ASSIGN(channel, ReadU8(data, offset));
        }
        DUCT_TRY(ReadLayerFlags(data, offset, layer));
        groups.layers.push_back(std::move(layer));
    }

    DUCT_TRY_ASSIGN(auto assignmentCount, ReadU32(data, offset));
    if (assignmentCount > table.ids.size())
        return Result<SceneGroups>::Err(InvalidGroups("Too many scene layer assignments"));
    for (std::uint32_t i = 0; i < assignmentCount; ++i) {
        DUCT_TRY_ASSIGN(auto entity, ReadSceneEntityId(data, offset));
        DUCT_TRY_ASSIGN(auto layer, ReadGroupId<SceneLayerId>(data, offset));
        if (!table.indices.contains(entity) || !layerIds.contains(layer) ||
            !groups.assignments.emplace(entity, layer).second)
            return Result<SceneGroups>::Err(InvalidGroups("Invalid or duplicate layer assignment"));
    }

    std::unordered_set<SelectionSetId, SelectionSetIdHash> setIds;
    DUCT_TRY_ASSIGN(auto setCount, ReadU32(data, offset));
    for (std::uint32_t i = 0; i < setCount; ++i) {
        SelectionSet set;
        DUCT_TRY_ASSIGN(set.id, ReadGroupId<SelectionSetId>(data, offset));
        if (set.id.IsNull() || !setIds.insert(set.id).second)
            return Result<SceneGroups>::Err(InvalidGroups("Invalid or duplicate selection set ID"));
        DUCT_TRY_ASSIGN(set.name, ReadGroupName(data, offset));
        DUCT_TRY_ASSIGN(auto memberCount, ReadU32(data, offset));
        if (memberCount > table.ids.size() ||
            memberCount > (data.size() - offset) / kSceneEntityIdSerializedSize)
            return Result<SceneGroups>::Err(InvalidGroups("Invalid selection set member count"));
        std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> members;
        for (std::uint32_t j = 0; j < memberCount; ++j) {
            DUCT_TRY_ASSIGN(auto member, ReadSceneEntityId(data, offset));
            if (!table.indices.contains(member) || !members.insert(member).second)
                return Result<SceneGroups>::Err(
                    InvalidGroups("Invalid or duplicate selection set member"));
            set.members.push_back(member);
        }
        groups.sets.push_back(std::move(set));
    }
    return Result<SceneGroups>::Ok(std::move(groups));
}

auto AppendGroupCount(std::vector<std::byte>& data, std::size_t count) -> Result<void> {
    if (count > std::numeric_limits<std::uint32_t>::max())
        return Result<void>::Err(InvalidGroups("Too many scene group records"));
    AppendU32(data, static_cast<std::uint32_t>(count));
    return Result<void>::Ok();
}

auto AppendGroups(std::vector<std::byte>& data, const World& world,
                  std::span<const EntitySaveRecord> records) -> Result<void> {
    const auto layers = world.GetLayers();
    const auto& defaultLayer = layers.front();
    AppendU8(data, LayerFlags(defaultLayer));
    for (auto channel : defaultLayer.colorSrgb)
        AppendU8(data, channel);
    DUCT_TRY(AppendGroupCount(data, layers.size() - 1));
    for (const auto& layer : layers.subspan(1)) {
        AppendGroupId(data, layer.id);
        DUCT_TRY(AppendString(data, layer.name));
        for (auto channel : layer.colorSrgb)
            AppendU8(data, channel);
        AppendU8(data, LayerFlags(layer));
    }

    const auto assignmentCount = std::ranges::count_if(records, [&](const auto& entity) {
        return !world.GetEntityLayer(entity.sceneId).IsNull();
    });
    DUCT_TRY(AppendGroupCount(data, static_cast<std::size_t>(assignmentCount)));
    for (const auto& entity : records) {
        const auto layer = world.GetEntityLayer(entity.sceneId);
        if (!layer.IsNull()) {
            AppendSceneEntityId(data, entity.sceneId);
            AppendGroupId(data, layer);
        }
    }

    const auto sets = world.GetSelectionSets();
    DUCT_TRY(AppendGroupCount(data, sets.size()));
    for (const auto& set : sets) {
        AppendGroupId(data, set.id);
        DUCT_TRY(AppendString(data, set.name));
        DUCT_TRY(AppendGroupCount(data, set.members.size()));
        for (auto member : set.members)
            AppendSceneEntityId(data, member);
    }
    return Result<void>::Ok();
}

struct ParsedComponentRecord {
    std::uint32_t entityIndex = 0;
    std::uint64_t typeHash = 0;
    std::uint32_t schemaVersion = 0;
    std::vector<std::byte> payload{};
};

struct OutComponentRecord {
    std::uint32_t entityIndex = 0;
    std::uint64_t typeHash = 0;
    std::uint32_t schemaVersion = 0;
    std::vector<std::byte> payload{};
};

// Report aggregation key only. File uniqueness is (entity, typeHash); schemaVersion
// is not part of that key.
struct UnknownReportKey {
    std::uint64_t typeHash = 0;
    std::uint32_t schemaVersion = 0;

    auto operator==(const UnknownReportKey& other) const noexcept -> bool {
        return typeHash == other.typeHash && schemaVersion == other.schemaVersion;
    }
};

struct UnknownReportKeyHash {
    auto operator()(const UnknownReportKey& key) const noexcept -> std::size_t {
        auto seed = std::hash<std::uint64_t>{}(key.typeHash);
        seed ^= std::hash<std::uint32_t>{}(key.schemaVersion) + 0x9e3779b97f4a7c15ULL +
                (seed << 6U) + (seed >> 2U);
        return seed;
    }
};

} // namespace

auto ReadEntityNames(std::span<const std::byte> data) -> Result<std::vector<EntityName>> {
    std::size_t offset = 0;
    DUCT_TRY_ASSIGN(auto table, ReadEntityTable(data, offset));
    std::vector<EntityName> names;
    names.reserve(table.ids.size());
    for (std::size_t i = 0; i < table.ids.size(); ++i) {
        names.push_back(
            {table.ids[i], table.metadata[i].parentSceneId, std::move(table.metadata[i].name)});
    }
    return Result<std::vector<EntityName>>::Ok(std::move(names));
}

Serializer::Serializer(duct::core::TypeRegistry& registry) : registry_(&registry) {}

auto Serializer::Save(const World& sceneWorld) const -> duct::Result<std::vector<std::byte>> {
    DUCT_TRY(RegisterPersistenceDefaults(*registry_));

    auto& world = sceneWorld.GetWorld();

    // Unknown records live in the World singleton; a missing store is a
    // mis-wire, never silently replaced.
    auto storeResult = world.GetSingleton<UnknownComponentStore>();
    if (storeResult.IsErr()) {
        return duct::Result<std::vector<std::byte>>::Err(
            duct::ErrorCode::ComponentRequired, "SceneUnknownComponentStore singleton required",
            duct::ErrorSubsystem::Application);
    }
    const auto& unknownStore = storeResult.Unwrap().get();

    // Every reflected type must be classified; an unclassified type would be
    // silently dropped from the file.
    std::string unclassifiedNames;
    registry_->ForEachComponent([&](const duct::core::ComponentTypeDesc& desc) {
        if (!FindComponentPersistence(desc.typeHash).has_value()) {
            if (!unclassifiedNames.empty()) {
                unclassifiedNames += ", ";
            }
            unclassifiedNames += desc.typeName;
        }
    });
    if (!unclassifiedNames.empty()) {
        return duct::Result<std::vector<std::byte>>::Err(
            duct::ErrorCode::InvalidData,
            "Scene save requires explicit persistence classification for every reflected "
            "component; unclassified: " +
                unclassifiedNames,
            duct::ErrorSubsystem::Serialization);
    }

    std::vector<const ComponentPersistenceEntry*> persistableEntries;
    std::vector<const ComponentPersistenceEntry*> forbiddenEntries;
    ForEachComponentPersistence([&](const ComponentPersistenceEntry& entry) {
        if (entry.persistence == ComponentPersistence::Persistable) {
            persistableEntries.push_back(&entry);
        } else {
            forbiddenEntries.push_back(&entry);
        }
    });
    std::sort(persistableEntries.begin(), persistableEntries.end(),
              [](const ComponentPersistenceEntry* left, const ComponentPersistenceEntry* right) {
                  return left->typeHash < right->typeHash;
              });

    // Validate the entire persistence set before walking its authored hierarchy.
    std::vector<EntitySaveRecord> records;
    bool missingSceneId = false;
    bool duplicateSceneId = false;
    std::unordered_map<duct::core::SceneEntityId, duct::ecs::EntityHandle,
                       duct::core::SceneEntityIdHash>
        sceneIdOwners;

    world.ForEachEntityWith<const Transform>(
        [&](duct::ecs::EntityHandle entity, const Transform& /*t*/) {
            EntitySaveRecord rec;
            rec.entity = entity;

            auto* sceneId = world.TryGetComponent<SceneId>(entity);
            if (sceneId == nullptr || sceneId->value.IsNull()) {
                missingSceneId = true;
                return;
            }
            rec.sceneId = sceneId->value;
            if (!sceneIdOwners.emplace(rec.sceneId, entity).second) {
                duplicateSceneId = true;
                return;
            }

            auto* parent = world.TryGetComponent<Parent>(entity);
            if (parent != nullptr && !parent->entity.IsNull()) {
                rec.parent = parent->entity;
                rec.hasParent = true;
            }

            auto* name = world.TryGetComponent<Name>(entity);
            if (name != nullptr && !name->value.empty()) {
                rec.name = name->value;
                rec.hasName = true;
            }

            auto* tag = world.TryGetComponent<Tag>(entity);
            if (tag != nullptr && !tag->value.empty()) {
                rec.tag = tag->value;
                rec.hasTag = true;
            }

            records.push_back(std::move(rec));
        });

    if (missingSceneId) {
        return duct::Result<std::vector<std::byte>>::Err(
            duct::ErrorCode::InvalidData,
            "Entity missing SceneId during save; create entities through SceneWorld",
            duct::ErrorSubsystem::Application);
    }
    if (duplicateSceneId) {
        return duct::Result<std::vector<std::byte>>::Err(duct::ErrorCode::AlreadyExists,
                                                         "Duplicate SceneEntityId during save",
                                                         duct::ErrorSubsystem::Application);
    }

    std::unordered_map<ecs::EntityHandle, std::size_t, ecs::EntityHandle::Hash> recordIndices;
    for (std::size_t i = 0; i < records.size(); ++i) {
        recordIndices.emplace(records[i].entity, i);
    }
    std::vector<EntitySaveRecord> ordered;
    ordered.reserve(records.size());
    auto pending = sceneWorld.GetRootEntities();
    std::ranges::reverse(pending);
    while (!pending.empty()) {
        const auto entity = pending.back();
        pending.pop_back();
        const auto record = recordIndices.find(entity);
        if (record == recordIndices.end()) {
            return duct::Result<std::vector<std::byte>>::Err(
                duct::ErrorCode::InvalidData, "Invalid or repeated entity in scene hierarchy",
                duct::ErrorSubsystem::Serialization);
        }
        ordered.push_back(std::move(records[record->second]));
        recordIndices.erase(record);
        const auto children = sceneWorld.GetChildren(entity);
        pending.insert(pending.end(), children.rbegin(), children.rend());
    }
    if (ordered.size() != records.size()) {
        return duct::Result<std::vector<std::byte>>::Err(
            duct::ErrorCode::InvalidData,
            "Scene hierarchy does not contain all persistent entities",
            duct::ErrorSubsystem::Serialization);
    }
    records = std::move(ordered);

    if (records.size() > std::numeric_limits<std::uint32_t>::max()) {
        return duct::Result<std::vector<std::byte>>::Err(duct::ErrorCode::InvalidData,
                                                         "Too many entities for scene save",
                                                         duct::ErrorSubsystem::Application);
    }
    const auto entityCount = static_cast<std::uint32_t>(records.size());

    // Store entries whose SceneEntityId is not in the live save set are a
    // destroyed-entity / index protocol break. Never drop them silently.
    for (const auto& [unknownId, unknownRecords] : unknownStore.byEntity) {
        (void)unknownRecords;
        if (sceneIdOwners.find(unknownId) == sceneIdOwners.end()) {
            return duct::Result<std::vector<std::byte>>::Err(
                duct::ErrorCode::InvalidData,
                "Unknown-component store contains SceneEntityId not present in the save set: " +
                    duct::core::FormatGuid(unknownId),
                duct::ErrorSubsystem::Serialization);
        }
    }

    // Resolve each parent handle to its persistent SceneEntityId.
    std::unordered_map<duct::ecs::EntityHandle, duct::core::SceneEntityId,
                       duct::ecs::EntityHandle::Hash>
        entityToSceneId;
    for (const auto& rec : records) {
        entityToSceneId[rec.entity] = rec.sceneId;
    }
    for (auto& rec : records) {
        if (rec.hasParent) {
            auto it = entityToSceneId.find(rec.parent);
            if (it == entityToSceneId.end()) {
                return duct::Result<std::vector<std::byte>>::Err(
                    duct::ErrorCode::InvalidData, "Parent entity not found in save set",
                    duct::ErrorSubsystem::Application);
            }
            rec.parentSceneId = it->second;
        }
    }

    // Forbidden types (e.g. CameraComponent) must never ride on a scene
    // entity; fail loudly instead of writing or silently skipping them.
    for (const auto& rec : records) {
        for (const auto* entry : forbiddenEntries) {
            if (entry->has(world, rec.entity)) {
                const std::string typeName = registry_->GetComponentType(entry->typeHash)
                                                 .Map([](auto type) { return type.get().typeName; })
                                                 .UnwrapOr("unknown");
                return duct::Result<std::vector<std::byte>>::Err(
                    duct::ErrorCode::InvalidData,
                    "Entity carries component forbidden from scene persistence (" + typeName +
                        "): " + duct::core::FormatGuid(rec.sceneId),
                    duct::ErrorSubsystem::Serialization);
            }
        }
    }

    // Assemble the record stream: identity-table order, then typeHash
    // ascending per entity. Records exist only when the component exists.
    std::vector<OutComponentRecord> outRecords;
    outRecords.reserve(records.size() * 2);
    for (std::uint32_t index = 0; index < entityCount; ++index) {
        const auto& rec = records[static_cast<std::size_t>(index)];

        std::vector<OutComponentRecord> entityRecords;
        for (const auto* entry : persistableEntries) {
            if (!entry->has(world, rec.entity)) {
                continue;
            }
            std::vector<std::byte> payload;
            DUCT_TRY(entry->writePayload(world, rec.entity, *registry_, payload));
            entityRecords.push_back(OutComponentRecord{
                .entityIndex = index,
                .typeHash = entry->typeHash,
                .schemaVersion = entry->schemaVersion,
                .payload = std::move(payload),
            });
        }

        auto unknownIt = unknownStore.byEntity.find(rec.sceneId);
        if (unknownIt != unknownStore.byEntity.end()) {
            for (const auto& unknown : unknownIt->second) {
                entityRecords.push_back(OutComponentRecord{
                    .entityIndex = index,
                    .typeHash = unknown.typeHash,
                    .schemaVersion = unknown.schemaVersion,
                    .payload = unknown.payload,
                });
            }
        }

        // (SceneEntityId, typeHash) may appear at most once. schemaVersion is
        // not part of uniqueness: a live persistable plus an unknown of the
        // same typeHash is dual authority and must fail.
        std::sort(entityRecords.begin(), entityRecords.end(),
                  [](const OutComponentRecord& left, const OutComponentRecord& right) {
                      return left.typeHash < right.typeHash;
                  });
        for (std::size_t i = 1; i < entityRecords.size(); ++i) {
            if (entityRecords[i].typeHash == entityRecords[i - 1].typeHash) {
                return duct::Result<std::vector<std::byte>>::Err(
                    duct::ErrorCode::InvalidData,
                    "Duplicate component record for (SceneEntityId, typeHash) during save",
                    duct::ErrorSubsystem::Serialization);
            }
        }
        for (auto& record : entityRecords) {
            outRecords.push_back(std::move(record));
        }
    }

    // Build the metadata envelope (Hierarchy / Name / Tag only).
    std::vector<std::byte> metadata;
    for (const auto& rec : records) {
        std::uint8_t flags = 0;
        if (rec.hasParent)
            flags |= kFlagHasParent;
        if (rec.hasName)
            flags |= kFlagHasName;
        if (rec.hasTag)
            flags |= kFlagHasTag;
        AppendU8(metadata, flags);

        if (rec.hasParent) {
            AppendSceneEntityId(metadata, rec.parentSceneId);
        }
        if (rec.hasName) {
            DUCT_TRY(AppendString(metadata, rec.name));
        }
        if (rec.hasTag) {
            DUCT_TRY(AppendString(metadata, rec.tag));
        }
    }
    if (metadata.size() > std::numeric_limits<std::uint32_t>::max()) {
        return duct::Result<std::vector<std::byte>>::Err(
            duct::ErrorCode::InvalidData, "Scene metadata section too large for scene save",
            duct::ErrorSubsystem::Application);
    }

    std::vector<std::byte> data;
    AppendU32(data, kSceneMagic);
    AppendU32(data, kSceneFormatVersion);
    AppendU32(data, entityCount);
    const auto bakedLightmap = sceneWorld.GetBakedLightmapAssetId();
    AppendU64(data, bakedLightmap.hi);
    AppendU64(data, bakedLightmap.lo);
    const auto lightmapSettings = sceneWorld.GetLightmapBakeSettings();
    AppendU32(data, std::bit_cast<std::uint32_t>(lightmapSettings.texelsPerMeter));
    AppendU32(data, lightmapSettings.preferredPageEdge);
    AppendU32(data, static_cast<std::uint32_t>(lightmapSettings.quality));

    // SceneEntityId table: entityCount * 16 bytes, in record order. This is the
    // persistent identity of each entity; record order is layout only, never id.
    for (const auto& rec : records) {
        AppendSceneEntityId(data, rec.sceneId);
    }

    AppendU32(data, static_cast<std::uint32_t>(metadata.size()));
    data.insert(data.end(), metadata.begin(), metadata.end());

    if (outRecords.size() > std::numeric_limits<std::uint32_t>::max()) {
        return duct::Result<std::vector<std::byte>>::Err(
            duct::ErrorCode::InvalidData, "Too many component records for scene save",
            duct::ErrorSubsystem::Application);
    }
    AppendU32(data, static_cast<std::uint32_t>(outRecords.size()));
    for (const auto& record : outRecords) {
        const auto& rec = records[static_cast<std::size_t>(record.entityIndex)];
        AppendSceneEntityId(data, rec.sceneId);
        AppendU64(data, record.typeHash);
        AppendU32(data, record.schemaVersion);
        if (record.payload.size() > std::numeric_limits<std::uint32_t>::max()) {
            return duct::Result<std::vector<std::byte>>::Err(
                duct::ErrorCode::InvalidData, "Component record payload too large for scene save",
                duct::ErrorSubsystem::Serialization);
        }
        AppendU32(data, static_cast<std::uint32_t>(record.payload.size()));
        AppendU32(data, duct::core::Crc32(std::span<const std::byte>{record.payload}));
        data.insert(data.end(), record.payload.begin(), record.payload.end());
    }

    DUCT_TRY(AppendGroups(data, sceneWorld, records));
    return duct::Result<std::vector<std::byte>>::Ok(std::move(data));
}

auto Serializer::Load(World& sceneWorld, std::span<const std::byte> data) const
    -> duct::Result<LoadReport> {
    return LoadImpl(sceneWorld, data, false);
}

auto Serializer::LoadForEditing(World& sceneWorld, std::span<const std::byte> data) const
    -> duct::Result<LoadReport> {
    return LoadImpl(sceneWorld, data, true);
}

auto Serializer::LoadImpl(World& sceneWorld, std::span<const std::byte> data,
                          bool migrateIrradianceVolumes) const -> duct::Result<LoadReport> {
    DUCT_TRY(RegisterPersistenceDefaults(*registry_));

    auto& world = sceneWorld.GetWorld();

    auto storeResult = world.GetSingleton<UnknownComponentStore>();
    if (storeResult.IsErr()) {
        return duct::Result<LoadReport>::Err(duct::ErrorCode::ComponentRequired,
                                             "SceneUnknownComponentStore singleton required",
                                             duct::ErrorSubsystem::Application);
    }
    auto& unknownStore = storeResult.Unwrap().get();

    // Require an empty world and empty store; violations are errors, never
    // silently repaired.
    if (world.GetEntityCount() != 0) {
        return duct::Result<LoadReport>::Err(duct::ErrorCode::InvalidData,
                                             "Scene load requires an empty world",
                                             duct::ErrorSubsystem::Application);
    }
    if (!unknownStore.byEntity.empty()) {
        return duct::Result<LoadReport>::Err(duct::ErrorCode::InvalidData,
                                             "Scene load requires an empty unknown-component store",
                                             duct::ErrorSubsystem::Application);
    }
    DUCT_TRY(sceneWorld.RebuildIndices());

    std::size_t offset = 0;
    DUCT_TRY_ASSIGN(auto table, ReadEntityTable(data, offset));
    auto& sceneIds = table.ids;
    auto& entityMetadata = table.metadata;
    auto& idToRecord = table.indices;
    const auto entityCount = static_cast<std::uint32_t>(sceneIds.size());

    // Validate structure, uniqueness, and payload CRCs before any World
    // mutation.
    auto recordCountRes = ReadU32(data, offset);
    if (recordCountRes.IsErr()) {
        return duct::Result<LoadReport>::Err(std::move(recordCountRes).TakeError());
    }
    const auto recordCount = recordCountRes.Unwrap();

    // Guard record storage against a malicious count before reserving; each
    // record header is entity(16) + typeHash(8) + schema(4) + size(4) + crc(4).
    constexpr std::uint64_t kRecordHeaderSize = kSceneEntityIdSerializedSize + 8 + 4 + 4 + 4;
    const std::size_t remainingRecordBytes = data.size() - offset;
    if (static_cast<std::uint64_t>(recordCount) > remainingRecordBytes / kRecordHeaderSize) {
        return duct::Result<LoadReport>::Err(duct::ErrorCode::InvalidData,
                                             "Scene component records extend beyond data",
                                             duct::ErrorSubsystem::Serialization);
    }

    std::vector<ParsedComponentRecord> parsedRecords;
    std::vector<std::unordered_set<std::uint64_t>> entityRecordTypes(entityCount);
    std::vector<std::uint32_t> transformRecordCount(entityCount, 0);
    parsedRecords.reserve(recordCount);
    for (std::uint32_t i = 0; i < recordCount; ++i) {
        auto entityIdRes = ReadSceneEntityId(data, offset);
        if (entityIdRes.IsErr()) {
            return duct::Result<LoadReport>::Err(std::move(entityIdRes).TakeError());
        }
        auto entityIt = idToRecord.find(entityIdRes.Unwrap());
        if (entityIt == idToRecord.end()) {
            return duct::Result<LoadReport>::Err(
                duct::ErrorCode::InvalidData, "Component record entity not found in scene id table",
                duct::ErrorSubsystem::Serialization);
        }
        const std::uint32_t entityIndex = entityIt->second;

        auto typeHashRes = ReadU64(data, offset);
        if (typeHashRes.IsErr()) {
            return duct::Result<LoadReport>::Err(std::move(typeHashRes).TakeError());
        }
        const auto typeHash = typeHashRes.Unwrap();

        auto schemaVersionRes = ReadU32(data, offset);
        if (schemaVersionRes.IsErr()) {
            return duct::Result<LoadReport>::Err(std::move(schemaVersionRes).TakeError());
        }
        const auto schemaVersion = schemaVersionRes.Unwrap();

        auto payloadSizeRes = ReadU32(data, offset);
        if (payloadSizeRes.IsErr()) {
            return duct::Result<LoadReport>::Err(std::move(payloadSizeRes).TakeError());
        }
        const auto payloadSize = payloadSizeRes.Unwrap();

        auto payloadCrcRes = ReadU32(data, offset);
        if (payloadCrcRes.IsErr()) {
            return duct::Result<LoadReport>::Err(std::move(payloadCrcRes).TakeError());
        }
        const auto payloadCrc = payloadCrcRes.Unwrap();

        if (static_cast<std::uint64_t>(offset) + payloadSize > data.size()) {
            return duct::Result<LoadReport>::Err(duct::ErrorCode::InvalidData,
                                                 "Component record payload extends beyond data",
                                                 duct::ErrorSubsystem::Serialization);
        }

        std::vector<std::byte> payload(data.begin() + static_cast<std::ptrdiff_t>(offset),
                                       data.begin() + static_cast<std::ptrdiff_t>(offset) +
                                           static_cast<std::ptrdiff_t>(payloadSize));
        offset += payloadSize;

        // CRC covers the payload bytes, unknown records included.
        if (duct::core::Crc32(std::span<const std::byte>{payload}) != payloadCrc) {
            return duct::Result<LoadReport>::Err(duct::ErrorCode::InvalidData,
                                                 "Component record payload CRC mismatch",
                                                 duct::ErrorSubsystem::Serialization);
        }

        if (!entityRecordTypes[entityIndex].insert(typeHash).second) {
            return duct::Result<LoadReport>::Err(
                duct::ErrorCode::InvalidData,
                "Duplicate component record for (SceneEntityId, typeHash)",
                duct::ErrorSubsystem::Serialization);
        }

        // Any Transform typeHash counts, including a schema-mismatch record.
        // A second Transform hash is already rejected by the uniqueness check.
        if (typeHash == Transform::StaticTypeHash()) {
            ++transformRecordCount[entityIndex];
        }

        parsedRecords.push_back(ParsedComponentRecord{
            .entityIndex = entityIndex,
            .typeHash = typeHash,
            .schemaVersion = schemaVersion,
            .payload = std::move(payload),
        });
    }

    // Every identity entity must carry exactly one Transform record.
    for (std::uint32_t i = 0; i < entityCount; ++i) {
        if (transformRecordCount[i] != 1) {
            return duct::Result<LoadReport>::Err(
                duct::ErrorCode::InvalidData,
                "Scene requires exactly one Transform record per entity",
                duct::ErrorSubsystem::Serialization);
        }
    }

    SceneGroups groups;
    if (table.version >= kSceneVersionWithGroups) {
        DUCT_TRY_ASSIGN(groups, ReadGroups(data, offset, table));
    }
    // The last supported section must end at EOF.
    if (offset != data.size()) {
        return duct::Result<LoadReport>::Err(duct::ErrorCode::InvalidData,
                                             "Trailing data after scene records",
                                             duct::ErrorSubsystem::Serialization);
    }

    auto failAfterMutation = [&](duct::Error error) -> duct::Result<LoadReport> {
        world.Clear();
        unknownStore.byEntity.clear();
        error = std::move(error).WithContext("Scene deserialization mutation was rolled back");
        auto rebuild = sceneWorld.RebuildIndices();
        if (rebuild.IsErr()) {
            error = std::move(error).WithRelated(std::move(rebuild).TakeError().WithContext(
                "Scene index rebuild after rollback failed"));
        }
        return duct::Result<LoadReport>::Err(std::move(error));
    };

    std::vector<duct::ecs::EntityHandle> createdEntities;
    createdEntities.reserve(entityCount);
    for (std::uint32_t i = 0; i < entityCount; ++i) {
        auto entityRes = sceneWorld.CreateEntityWithId(sceneIds[i]);
        if (entityRes.IsErr()) {
            return failAfterMutation(entityRes.GetError());
        }
        createdEntities.push_back(entityRes.Unwrap());
    }

    // Both readers admit known component schemas that omit defaulted fields.
    // Editing additionally admits the IrradianceVolume schema-1 migration.
    std::uint32_t migratedIrradianceVolumes = 0;
    std::vector<std::vector<UnknownComponentRecord>> pendingUnknowns(entityCount);
    for (const auto& record : parsedRecords) {
        auto entity = createdEntities[static_cast<std::size_t>(record.entityIndex)];
        auto entry = FindComponentPersistence(record.typeHash);
        const bool sphereLight = record.typeHash == PointLight::StaticTypeHash() ||
                                 record.typeHash == SpotLight::StaticTypeHash();
        const bool rectangleLight = record.typeHash == RectangleLight::StaticTypeHash();
        const bool meshRenderer = record.typeHash == MeshRenderer::StaticTypeHash();
        const bool ocean = record.typeHash == OceanComponent::StaticTypeHash();
        const bool environment = record.typeHash == EnvironmentComponent::StaticTypeHash();
        const bool directionalLight = record.typeHash == DirectionalLight::StaticTypeHash();
        if (environment && record.schemaVersion == 5) {
            auto read = ReadEnvironmentSchema5(world, entity, *registry_, record.payload);
            if (read.IsErr())
                return failAfterMutation(read.GetError());
        } else if (entry.has_value() &&
                   (*entry)->persistence == ComponentPersistence::Persistable &&
                   (record.schemaVersion == (*entry)->schemaVersion ||
                    (sphereLight && record.schemaVersion >= 1 && record.schemaVersion <= 4 &&
                     (*entry)->schemaVersion == 5) ||
                    (rectangleLight && record.schemaVersion >= 1 && record.schemaVersion <= 3 &&
                     (*entry)->schemaVersion == 4) ||
                    (directionalLight && record.schemaVersion >= 3 && record.schemaVersion <= 6 &&
                     (*entry)->schemaVersion == 7) ||
                    (environment && record.schemaVersion >= 1 && record.schemaVersion <= 7 &&
                     (*entry)->schemaVersion == 8) ||
                    (ocean && (record.schemaVersion == 1 || record.schemaVersion == 2) &&
                     (*entry)->schemaVersion == 3) ||
                    (meshRenderer && record.schemaVersion >= 1 && record.schemaVersion <= 2 &&
                     (*entry)->schemaVersion == 3))) {
            auto readRes = (*entry)->readPayload(world, entity, *registry_, record.payload);
            if (readRes.IsErr()) {
                return failAfterMutation(readRes.GetError());
            }
        } else if (migrateIrradianceVolumes && record.schemaVersion == 1 &&
                   record.typeHash == IrradianceVolume::StaticTypeHash()) {
            auto migrated = ReadIrradianceVolumeSchema1(world, entity, *registry_, record.payload);
            if (migrated.IsErr())
                return failAfterMutation(migrated.GetError());
            ++migratedIrradianceVolumes;
        } else {
            auto& list = pendingUnknowns[static_cast<std::size_t>(record.entityIndex)];
            list.push_back(UnknownComponentRecord{
                .typeHash = record.typeHash,
                .schemaVersion = record.schemaVersion,
                .payload = record.payload,
            });
        }
    }

    for (std::uint32_t i = 0; i < entityCount; ++i) {
        const auto& meta = entityMetadata[static_cast<std::size_t>(i)];
        auto entity = createdEntities[static_cast<std::size_t>(i)];

        if (meta.hasParent) {
            auto parent = sceneWorld.FindBySceneId(meta.parentSceneId);
            if (!parent.has_value()) {
                return failAfterMutation(
                    duct::Error(duct::ErrorCode::InvalidData,
                                "Parent SceneEntityId does not resolve after entity creation",
                                duct::ErrorSubsystem::Serialization));
            }
            auto setParentRes = sceneWorld.SetParent(entity, parent.value());
            if (setParentRes.IsErr()) {
                return failAfterMutation(setParentRes.GetError());
            }
        }
        if (meta.hasName) {
            auto setNameRes = sceneWorld.SetName(entity, meta.name);
            if (setNameRes.IsErr()) {
                return failAfterMutation(setNameRes.GetError());
            }
        }
        if (meta.hasTag) {
            auto setTagRes = sceneWorld.SetTag(entity, meta.tag);
            if (setTagRes.IsErr()) {
                return failAfterMutation(setTagRes.GetError());
            }
        }
    }

    // Build the report before the store commit below, which moves the records
    // out of pendingUnknowns; entities are collected in identity-table order.
    LoadReport report;
    report.entityCount = entityCount;
    report.migratedIrradianceVolumes = migratedIrradianceVolumes;
    std::unordered_map<UnknownReportKey, std::uint32_t, UnknownReportKeyHash> unknownKeyToReport;
    for (std::uint32_t i = 0; i < entityCount; ++i) {
        for (const auto& record : pendingUnknowns[static_cast<std::size_t>(i)]) {
            const UnknownReportKey key{record.typeHash, record.schemaVersion};
            auto found = unknownKeyToReport.find(key);
            std::uint32_t reportIndex = 0;
            if (found == unknownKeyToReport.end()) {
                reportIndex = static_cast<std::uint32_t>(report.unknownComponents.size());
                unknownKeyToReport.emplace(key, reportIndex);
                report.unknownComponents.push_back(UnknownComponentReport{
                    .typeHash = record.typeHash,
                    .schemaVersion = record.schemaVersion,
                    .count = 0,
                    .entities = {},
                });
            } else {
                reportIndex = found->second;
            }
            auto& entry = report.unknownComponents[static_cast<std::size_t>(reportIndex)];
            ++entry.count;
            entry.entities.push_back(sceneIds[i]);
        }
    }

    for (std::uint32_t i = 0; i < entityCount; ++i) {
        auto& list = pendingUnknowns[static_cast<std::size_t>(i)];
        if (!list.empty()) {
            unknownStore.byEntity[sceneIds[i]] = std::move(list);
        }
    }

    // Rebuild indices for consistency.
    auto rebuildRes = sceneWorld.RebuildIndices();
    if (rebuildRes.IsErr()) {
        return failAfterMutation(rebuildRes.GetError());
    }

    sceneWorld.SetBakedLightmapAssetId(table.bakedLightmapAssetId);
    DUCT_TRY(sceneWorld.SetLightmapBakeSettings(table.lightmapSettings));
    sceneWorld.layers_ = std::move(groups.layers);
    sceneWorld.entityLayers_ = std::move(groups.assignments);
    sceneWorld.selectionSets_ = std::move(groups.sets);
    return duct::Result<LoadReport>::Ok(std::move(report));
}

} // namespace duct::scene
