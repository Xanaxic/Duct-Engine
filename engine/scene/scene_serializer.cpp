#include "scene_serializer.h"

#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/name_tag.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/serialization/asset_reflection_bridge.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"
#include "engine/serialization/reflection_macros.h"

#include <bit>
#include <cstring>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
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
// The scene format is intentionally current-schema only. Version mismatches
// signal layout drift and must fail rather than guessing at missing sections.
constexpr std::uint32_t kSceneVersion = 5;

constexpr std::uint8_t kFlagHasParent = 1 << 0;
constexpr std::uint8_t kFlagHasName = 1 << 1;
constexpr std::uint8_t kFlagHasTag = 1 << 2;
constexpr std::uint8_t kFlagHasMeshRenderer = 1 << 3;
constexpr std::uint8_t kFlagHasDirectionalLight = 1 << 4;
constexpr std::uint8_t kFlagHasEnvironment = 1 << 5;
constexpr std::uint8_t kKnownMetadataFlags = kFlagHasParent | kFlagHasName | kFlagHasTag |
                                             kFlagHasMeshRenderer | kFlagHasDirectionalLight |
                                             kFlagHasEnvironment;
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
                                       "Scene metadata string too large for scene save");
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
                                                "Scene data ended while reading u32");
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
                                               "Scene data ended while reading u8");
    }
    return duct::Result<std::uint8_t>::Ok(static_cast<std::uint8_t>(data[offset++]));
}

auto ReadU64(std::span<const std::byte> data, std::size_t& offset) -> duct::Result<std::uint64_t> {
    if (offset + sizeof(std::uint64_t) > data.size()) {
        return duct::Result<std::uint64_t>::Err(duct::ErrorCode::InvalidData,
                                                "Scene data ended while reading u64");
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
        return duct::Result<duct::core::SceneEntityId>::Err(hiRes.GetError(),
                                                            std::string(hiRes.GetMessage()));
    }
    auto loRes = ReadU64(data, offset);
    if (loRes.IsErr()) {
        return duct::Result<duct::core::SceneEntityId>::Err(loRes.GetError(),
                                                            std::string(loRes.GetMessage()));
    }
    return duct::Result<duct::core::SceneEntityId>::Ok(
        duct::core::SceneEntityId{hiRes.Unwrap(), loRes.Unwrap()});
}

auto ReadString(std::span<const std::byte> data, std::size_t& offset) -> duct::Result<std::string> {
    auto lengthResult = ReadU32(data, offset);
    if (lengthResult.IsErr()) {
        return duct::Result<std::string>::Err(lengthResult.GetError(),
                                              std::string(lengthResult.GetMessage()));
    }
    auto length = lengthResult.Unwrap();
    if (offset + length > data.size()) {
        return duct::Result<std::string>::Err(duct::ErrorCode::InvalidData,
                                              "Scene string extends beyond data");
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
    bool hasMeshRenderer = false;
    bool hasDirectionalLight = false;
    bool hasEnvironment = false;
};

} // namespace

SceneSerializer::SceneSerializer(duct::core::TypeRegistry& registry) : registry_(&registry) {}

auto SceneSerializer::Save(const SceneWorld& sceneWorld) const
    -> duct::Result<std::vector<std::byte>> {
    // Register Transform reflection idempotently
    serial::ReflectionRegistry refReg(*registry_);
    auto regResult = Transform::RegisterReflection(refReg);
    if (regResult.IsErr()) {
        return duct::Result<std::vector<std::byte>>::Err(regResult.GetError(),
                                                         std::string(regResult.GetMessage()));
    }

    auto& world = sceneWorld.GetWorld();

    // Collect entity records in order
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
            "Entity missing SceneId during save; create entities through SceneWorld");
    }
    if (duplicateSceneId) {
        return duct::Result<std::vector<std::byte>>::Err(duct::ErrorCode::AlreadyExists,
                                                         "Duplicate SceneEntityId during save");
    }

    if (records.size() > std::numeric_limits<std::uint32_t>::max()) {
        return duct::Result<std::vector<std::byte>>::Err(duct::ErrorCode::InvalidData,
                                                         "Too many entities for scene save");
    }
    auto entityCount = static_cast<std::uint32_t>(records.size());

    // Resolve each parent handle to its persistent SceneEntityId.
    std::unordered_map<duct::ecs::EntityHandle, duct::core::SceneEntityId,
                       duct::ecs::EntityHandle::Hash>
        entityToSceneId;
    for (auto& rec : records) {
        entityToSceneId[rec.entity] = rec.sceneId;
    }
    for (auto& rec : records) {
        if (rec.hasParent) {
            auto it = entityToSceneId.find(rec.parent);
            if (it == entityToSceneId.end()) {
                return duct::Result<std::vector<std::byte>>::Err(
                    duct::ErrorCode::InvalidData, "Parent entity not found in save set");
            }
            rec.parentSceneId = it->second;
        }
    }

    // Build transform section using BinaryWriter
    serial::BinaryWriter transformWriter(*registry_);
    transformWriter.BeginDocument();
    for (auto& rec : records) {
        auto* transform = world.TryGetComponent<Transform>(rec.entity);
        if (transform == nullptr) {
            return duct::Result<std::vector<std::byte>>::Err(
                duct::ErrorCode::InvalidData, "Entity missing Transform during save");
        }
        auto writeRes = transformWriter.WriteObject(transform, Transform::StaticTypeHash());
        if (writeRes.IsErr()) {
            return duct::Result<std::vector<std::byte>>::Err(writeRes.GetError(),
                                                             std::string(writeRes.GetMessage()));
        }
    }
    auto transformDataResult = transformWriter.EndDocument();
    if (transformDataResult.IsErr()) {
        return duct::Result<std::vector<std::byte>>::Err(
            transformDataResult.GetError(), std::string(transformDataResult.GetMessage()));
    }
    auto transformData = std::move(transformDataResult).Unwrap();
    if (transformData.size() > std::numeric_limits<std::uint32_t>::max()) {
        return duct::Result<std::vector<std::byte>>::Err(
            duct::ErrorCode::InvalidData, "Transform section too large for scene save");
    }

    // Register MeshRenderer reflection (idempotent)
    auto meshRegResult = MeshRenderer::RegisterReflection(refReg);
    if (meshRegResult.IsErr()) {
        return duct::Result<std::vector<std::byte>>::Err(meshRegResult.GetError(),
                                                         std::string(meshRegResult.GetMessage()));
    }

    // Build MeshRenderer section using BinaryWriter
    serial::BinaryWriter meshWriter(*registry_);
    meshWriter.BeginDocument();
    for (auto& rec : records) {
        auto* meshRenderer = world.TryGetComponent<MeshRenderer>(rec.entity);
        if (meshRenderer != nullptr) {
            rec.hasMeshRenderer = true;
            auto writeRes = meshWriter.WriteObject(meshRenderer, MeshRenderer::StaticTypeHash());
            if (writeRes.IsErr()) {
                return duct::Result<std::vector<std::byte>>::Err(
                    writeRes.GetError(), std::string(writeRes.GetMessage()));
            }
        } else {
            // Write a default MeshRenderer placeholder so we always have entityCount objects.
            MeshRenderer defaultMR;
            auto writeRes = meshWriter.WriteObject(&defaultMR, MeshRenderer::StaticTypeHash());
            if (writeRes.IsErr()) {
                return duct::Result<std::vector<std::byte>>::Err(
                    writeRes.GetError(), std::string(writeRes.GetMessage()));
            }
        }
    }
    auto meshDataResult = meshWriter.EndDocument();
    if (meshDataResult.IsErr()) {
        return duct::Result<std::vector<std::byte>>::Err(meshDataResult.GetError(),
                                                         std::string(meshDataResult.GetMessage()));
    }
    auto meshData = std::move(meshDataResult).Unwrap();
    if (meshData.size() > std::numeric_limits<std::uint32_t>::max()) {
        return duct::Result<std::vector<std::byte>>::Err(
            duct::ErrorCode::InvalidData, "MeshRenderer section too large for scene save");
    }

    // Register DirectionalLight reflection (idempotent)
    auto lightRegResult = DirectionalLight::RegisterReflection(refReg);
    if (lightRegResult.IsErr()) {
        return duct::Result<std::vector<std::byte>>::Err(lightRegResult.GetError(),
                                                         std::string(lightRegResult.GetMessage()));
    }

    // Build DirectionalLight section using BinaryWriter. Like MeshRenderer, write one
    // placeholder per entity so section object count always matches entityCount.
    serial::BinaryWriter lightWriter(*registry_);
    lightWriter.BeginDocument();
    for (auto& rec : records) {
        auto* light = world.TryGetComponent<DirectionalLight>(rec.entity);
        if (light != nullptr) {
            rec.hasDirectionalLight = true;
            auto writeRes = lightWriter.WriteObject(light, DirectionalLight::StaticTypeHash());
            if (writeRes.IsErr()) {
                return duct::Result<std::vector<std::byte>>::Err(
                    writeRes.GetError(), std::string(writeRes.GetMessage()));
            }
        } else {
            DirectionalLight defaultLight;
            auto writeRes =
                lightWriter.WriteObject(&defaultLight, DirectionalLight::StaticTypeHash());
            if (writeRes.IsErr()) {
                return duct::Result<std::vector<std::byte>>::Err(
                    writeRes.GetError(), std::string(writeRes.GetMessage()));
            }
        }
    }
    auto lightDataResult = lightWriter.EndDocument();
    if (lightDataResult.IsErr()) {
        return duct::Result<std::vector<std::byte>>::Err(lightDataResult.GetError(),
                                                         std::string(lightDataResult.GetMessage()));
    }
    auto lightData = std::move(lightDataResult).Unwrap();
    if (lightData.size() > std::numeric_limits<std::uint32_t>::max()) {
        return duct::Result<std::vector<std::byte>>::Err(
            duct::ErrorCode::InvalidData, "DirectionalLight section too large for scene save");
    }

    auto environmentRegResult = EnvironmentComponent::RegisterReflection(refReg);
    if (environmentRegResult.IsErr()) {
        return duct::Result<std::vector<std::byte>>::Err(
            environmentRegResult.GetError(), std::string(environmentRegResult.GetMessage()));
    }

    // Store one object per entity so metadata flags decide component presence;
    // placeholder records are layout padding, not semantic defaults.
    serial::BinaryWriter environmentWriter(*registry_);
    environmentWriter.BeginDocument();
    for (auto& rec : records) {
        auto* environment = world.TryGetComponent<EnvironmentComponent>(rec.entity);
        if (environment != nullptr) {
            rec.hasEnvironment = true;
            auto writeRes =
                environmentWriter.WriteObject(environment, EnvironmentComponent::StaticTypeHash());
            if (writeRes.IsErr()) {
                return duct::Result<std::vector<std::byte>>::Err(
                    writeRes.GetError(), std::string(writeRes.GetMessage()));
            }
        } else {
            EnvironmentComponent defaultEnvironment;
            auto writeRes = environmentWriter.WriteObject(&defaultEnvironment,
                                                          EnvironmentComponent::StaticTypeHash());
            if (writeRes.IsErr()) {
                return duct::Result<std::vector<std::byte>>::Err(
                    writeRes.GetError(), std::string(writeRes.GetMessage()));
            }
        }
    }
    auto environmentDataResult = environmentWriter.EndDocument();
    if (environmentDataResult.IsErr()) {
        return duct::Result<std::vector<std::byte>>::Err(
            environmentDataResult.GetError(), std::string(environmentDataResult.GetMessage()));
    }
    auto environmentData = std::move(environmentDataResult).Unwrap();
    if (environmentData.size() > std::numeric_limits<std::uint32_t>::max()) {
        return duct::Result<std::vector<std::byte>>::Err(
            duct::ErrorCode::InvalidData, "Environment section too large for scene save");
    }

    // Build scene buffer
    std::vector<std::byte> data;

    // Header
    AppendU32(data, kSceneMagic);
    AppendU32(data, kSceneVersion);
    AppendU32(data, entityCount);
    auto transformSectionSize = static_cast<std::uint32_t>(transformData.size());
    AppendU32(data, transformSectionSize);

    // SceneEntityId table: entityCount * 16 bytes, in record order. This is the
    // persistent identity of each entity; record order is layout only, never id.
    for (auto& rec : records) {
        AppendSceneEntityId(data, rec.sceneId);
    }

    // Transform section
    data.insert(data.end(), transformData.begin(), transformData.end());

    // MeshRenderer section
    auto meshSectionSize = static_cast<std::uint32_t>(meshData.size());
    AppendU32(data, meshSectionSize);
    data.insert(data.end(), meshData.begin(), meshData.end());

    // DirectionalLight section
    auto lightSectionSize = static_cast<std::uint32_t>(lightData.size());
    AppendU32(data, lightSectionSize);
    data.insert(data.end(), lightData.begin(), lightData.end());

    // Environment section
    auto environmentSectionSize = static_cast<std::uint32_t>(environmentData.size());
    AppendU32(data, environmentSectionSize);
    data.insert(data.end(), environmentData.begin(), environmentData.end());

    // Metadata section
    for (auto& rec : records) {
        std::uint8_t flags = 0;
        if (rec.hasParent)
            flags |= kFlagHasParent;
        if (rec.hasName)
            flags |= kFlagHasName;
        if (rec.hasTag)
            flags |= kFlagHasTag;
        if (rec.hasMeshRenderer)
            flags |= kFlagHasMeshRenderer;
        if (rec.hasDirectionalLight)
            flags |= kFlagHasDirectionalLight;
        if (rec.hasEnvironment)
            flags |= kFlagHasEnvironment;
        AppendU8(data, flags);

        if (rec.hasParent) {
            AppendSceneEntityId(data, rec.parentSceneId);
        }
        if (rec.hasName) {
            auto appendResult = AppendString(data, rec.name);
            if (appendResult.IsErr()) {
                return duct::Result<std::vector<std::byte>>::Err(
                    appendResult.GetError(), std::string(appendResult.GetMessage()));
            }
        }
        if (rec.hasTag) {
            auto appendResult = AppendString(data, rec.tag);
            if (appendResult.IsErr()) {
                return duct::Result<std::vector<std::byte>>::Err(
                    appendResult.GetError(), std::string(appendResult.GetMessage()));
            }
        }
    }

    return duct::Result<std::vector<std::byte>>::Ok(std::move(data));
}

auto SceneSerializer::Load(SceneWorld& sceneWorld, std::span<const std::byte> data) const
    -> duct::Result<void> {
    auto& world = sceneWorld.GetWorld();

    // Require empty world
    if (world.GetEntityCount() != 0) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Scene load requires an empty world");
    }
    auto initialRebuildRes = sceneWorld.RebuildIndices();
    if (initialRebuildRes.IsErr()) {
        return duct::Result<void>::Err(initialRebuildRes.GetError(),
                                       std::string(initialRebuildRes.GetMessage()));
    }

    // Validate minimum header size
    if (data.size() < 16) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Data too small for scene header");
    }

    std::size_t offset = 0;

    // Read header
    auto magicRes = ReadU32(data, offset);
    if (magicRes.IsErr()) {
        return duct::Result<void>::Err(magicRes.GetError(), std::string(magicRes.GetMessage()));
    }
    if (magicRes.Unwrap() != kSceneMagic) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "Invalid scene magic");
    }

    auto versionRes = ReadU32(data, offset);
    if (versionRes.IsErr()) {
        return duct::Result<void>::Err(versionRes.GetError(), std::string(versionRes.GetMessage()));
    }
    auto version = versionRes.Unwrap();
    if (version != kSceneVersion) {
        return duct::Result<void>::Err(duct::ErrorCode::SchemaVersionMismatch,
                                       "Scene data does not match the current schema version");
    }

    auto entityCountRes = ReadU32(data, offset);
    if (entityCountRes.IsErr()) {
        return duct::Result<void>::Err(entityCountRes.GetError(),
                                       std::string(entityCountRes.GetMessage()));
    }
    auto entityCount = entityCountRes.Unwrap();

    auto transformSizeRes = ReadU32(data, offset);
    if (transformSizeRes.IsErr()) {
        return duct::Result<void>::Err(transformSizeRes.GetError(),
                                       std::string(transformSizeRes.GetMessage()));
    }
    auto transformSectionSize = transformSizeRes.Unwrap();

    // Read the SceneEntityId table. Validate the full table range before reserving
    // storage so malformed counts return Result errors instead of allocator failures.
    const std::size_t remainingIdTableBytes = data.size() - offset;
    if (static_cast<std::size_t>(entityCount) >
        remainingIdTableBytes / kSceneEntityIdSerializedSize) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "SceneEntityId table extends beyond data");
    }

    // Validate no null and no duplicate ids before touching the world.
    std::vector<duct::core::SceneEntityId> sceneIds;
    sceneIds.reserve(entityCount);
    std::unordered_map<duct::core::SceneEntityId, std::uint32_t, duct::core::SceneEntityIdHash>
        idToRecord;
    for (std::uint32_t i = 0; i < entityCount; ++i) {
        auto idRes = ReadSceneEntityId(data, offset);
        if (idRes.IsErr()) {
            return duct::Result<void>::Err(idRes.GetError(), std::string(idRes.GetMessage()));
        }
        auto id = idRes.Unwrap();
        if (id.IsNull()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Null SceneEntityId in scene id table");
        }
        if (!idToRecord.emplace(id, i).second) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Duplicate SceneEntityId in scene id table");
        }
        sceneIds.push_back(id);
    }

    // Validate bounds
    if (offset + transformSectionSize > data.size()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Transform section extends beyond data");
    }

    // Register Transform reflection idempotently
    serial::ReflectionRegistry refReg(*registry_);
    auto regResult = Transform::RegisterReflection(refReg);
    if (regResult.IsErr()) {
        return duct::Result<void>::Err(regResult.GetError(), std::string(regResult.GetMessage()));
    }

    // Read transform section via BinaryReader
    serial::BinaryReader transformReader(*registry_);
    std::span<const std::byte> transformSpan(data.data() + offset, transformSectionSize);
    auto beginRes = transformReader.BeginDocument(transformSpan);
    if (beginRes.IsErr()) {
        return duct::Result<void>::Err(beginRes.GetError(), std::string(beginRes.GetMessage()));
    }
    if (transformReader.GetObjectCount() != entityCount) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Transform object count mismatch");
    }
    auto checksumRes = transformReader.ValidateChecksum();
    if (checksumRes.IsErr()) {
        return duct::Result<void>::Err(checksumRes.GetError(),
                                       std::string(checksumRes.GetMessage()));
    }

    offset += transformSectionSize;

    // Read MeshRenderer section
    std::vector<MeshRenderer> loadedMeshRenderers;
    {
        // Register MeshRenderer reflection (idempotent)
        auto meshRegResult = MeshRenderer::RegisterReflection(refReg);
        if (meshRegResult.IsErr()) {
            return duct::Result<void>::Err(meshRegResult.GetError(),
                                           std::string(meshRegResult.GetMessage()));
        }

        auto meshSizeRes = ReadU32(data, offset);
        if (meshSizeRes.IsErr()) {
            return duct::Result<void>::Err(meshSizeRes.GetError(),
                                           std::string(meshSizeRes.GetMessage()));
        }
        auto meshSectionSize = meshSizeRes.Unwrap();

        if (offset + meshSectionSize > data.size()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "MeshRenderer section extends beyond data");
        }

        serial::BinaryReader meshReader(*registry_);
        std::span<const std::byte> meshSpan(data.data() + offset, meshSectionSize);
        auto meshBeginRes = meshReader.BeginDocument(meshSpan);
        if (meshBeginRes.IsErr()) {
            return duct::Result<void>::Err(meshBeginRes.GetError(),
                                           std::string(meshBeginRes.GetMessage()));
        }
        if (meshReader.GetObjectCount() != entityCount) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "MeshRenderer object count mismatch");
        }
        auto meshChecksumRes = meshReader.ValidateChecksum();
        if (meshChecksumRes.IsErr()) {
            return duct::Result<void>::Err(meshChecksumRes.GetError(),
                                           std::string(meshChecksumRes.GetMessage()));
        }

        loadedMeshRenderers.resize(entityCount);
        for (std::uint32_t i = 0; i < entityCount; ++i) {
            auto readRes =
                meshReader.ReadObject(&loadedMeshRenderers[i], MeshRenderer::StaticTypeHash());
            if (readRes.IsErr()) {
                return duct::Result<void>::Err(readRes.GetError(),
                                               std::string(readRes.GetMessage()));
            }
        }
        if (!meshReader.HasReadAllObjects()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "MeshRenderer section contains unread object payload");
        }

        offset += meshSectionSize;
    }

    // Read DirectionalLight section
    std::vector<DirectionalLight> loadedDirectionalLights;
    {
        auto lightRegResult = DirectionalLight::RegisterReflection(refReg);
        if (lightRegResult.IsErr()) {
            return duct::Result<void>::Err(lightRegResult.GetError(),
                                           std::string(lightRegResult.GetMessage()));
        }

        auto lightSizeRes = ReadU32(data, offset);
        if (lightSizeRes.IsErr()) {
            return duct::Result<void>::Err(lightSizeRes.GetError(),
                                           std::string(lightSizeRes.GetMessage()));
        }
        auto lightSectionSize = lightSizeRes.Unwrap();

        if (offset + lightSectionSize > data.size()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "DirectionalLight section extends beyond data");
        }

        serial::BinaryReader lightReader(*registry_);
        std::span<const std::byte> lightSpan(data.data() + offset, lightSectionSize);
        auto lightBeginRes = lightReader.BeginDocument(lightSpan);
        if (lightBeginRes.IsErr()) {
            return duct::Result<void>::Err(lightBeginRes.GetError(),
                                           std::string(lightBeginRes.GetMessage()));
        }
        if (lightReader.GetObjectCount() != entityCount) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "DirectionalLight object count mismatch");
        }
        auto lightChecksumRes = lightReader.ValidateChecksum();
        if (lightChecksumRes.IsErr()) {
            return duct::Result<void>::Err(lightChecksumRes.GetError(),
                                           std::string(lightChecksumRes.GetMessage()));
        }

        loadedDirectionalLights.resize(entityCount);
        for (std::uint32_t i = 0; i < entityCount; ++i) {
            auto readRes = lightReader.ReadObject(&loadedDirectionalLights[i],
                                                  DirectionalLight::StaticTypeHash());
            if (readRes.IsErr()) {
                return duct::Result<void>::Err(readRes.GetError(),
                                               std::string(readRes.GetMessage()));
            }
        }
        if (!lightReader.HasReadAllObjects()) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "DirectionalLight section contains unread object payload");
        }

        offset += lightSectionSize;
    }

    // Read Environment section
    std::vector<EnvironmentComponent> loadedEnvironments;
    {
        auto environmentRegResult = EnvironmentComponent::RegisterReflection(refReg);
        if (environmentRegResult.IsErr()) {
            return duct::Result<void>::Err(environmentRegResult.GetError(),
                                           std::string(environmentRegResult.GetMessage()));
        }

        auto environmentSizeRes = ReadU32(data, offset);
        if (environmentSizeRes.IsErr()) {
            return duct::Result<void>::Err(environmentSizeRes.GetError(),
                                           std::string(environmentSizeRes.GetMessage()));
        }
        auto environmentSectionSize = environmentSizeRes.Unwrap();

        if (offset + environmentSectionSize > data.size()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Environment section extends beyond data");
        }

        serial::BinaryReader environmentReader(*registry_);
        std::span<const std::byte> environmentSpan(data.data() + offset, environmentSectionSize);
        auto environmentBeginRes = environmentReader.BeginDocument(environmentSpan);
        if (environmentBeginRes.IsErr()) {
            return duct::Result<void>::Err(environmentBeginRes.GetError(),
                                           std::string(environmentBeginRes.GetMessage()));
        }
        if (environmentReader.GetObjectCount() != entityCount) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Environment object count mismatch");
        }
        auto environmentChecksumRes = environmentReader.ValidateChecksum();
        if (environmentChecksumRes.IsErr()) {
            return duct::Result<void>::Err(environmentChecksumRes.GetError(),
                                           std::string(environmentChecksumRes.GetMessage()));
        }

        loadedEnvironments.resize(entityCount);
        for (std::uint32_t i = 0; i < entityCount; ++i) {
            auto readRes = environmentReader.ReadObject(&loadedEnvironments[i],
                                                        EnvironmentComponent::StaticTypeHash());
            if (readRes.IsErr()) {
                return duct::Result<void>::Err(readRes.GetError(),
                                               std::string(readRes.GetMessage()));
            }
        }
        if (!environmentReader.HasReadAllObjects()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Environment section contains unread object payload");
        }

        offset += environmentSectionSize;
    }

    auto failAfterMutation = [&](duct::ErrorCode code, std::string message) -> duct::Result<void> {
        world.Clear();
        (void)sceneWorld.RebuildIndices();
        return duct::Result<void>::Err(code, std::move(message));
    };

    // Create entities and apply transforms
    std::vector<duct::ecs::EntityHandle> createdEntities;
    createdEntities.reserve(entityCount);

    for (std::uint32_t i = 0; i < entityCount; ++i) {
        auto entityRes = sceneWorld.CreateEntityWithId(sceneIds[i]);
        if (entityRes.IsErr()) {
            return failAfterMutation(entityRes.GetError(), std::string(entityRes.GetMessage()));
        }
        auto entity = entityRes.Unwrap();
        createdEntities.push_back(entity);

        Transform loadedTransform;
        auto readRes = transformReader.ReadObject(&loadedTransform, Transform::StaticTypeHash());
        if (readRes.IsErr()) {
            return failAfterMutation(readRes.GetError(), std::string(readRes.GetMessage()));
        }

        auto& existingTransform = world.GetComponent<Transform>(entity).Unwrap().get();
        existingTransform = loadedTransform;
    }
    if (!transformReader.HasReadAllObjects()) {
        return failAfterMutation(duct::ErrorCode::InvalidData,
                                 "Transform section contains unread object payload");
    }

    // Read metadata
    for (std::uint32_t i = 0; i < entityCount; ++i) {
        if (offset >= data.size()) {
            return failAfterMutation(duct::ErrorCode::InvalidData, "Metadata truncated");
        }

        auto flagsRes = ReadU8(data, offset);
        if (flagsRes.IsErr()) {
            return failAfterMutation(flagsRes.GetError(), std::string(flagsRes.GetMessage()));
        }
        auto flags = flagsRes.Unwrap();
        if ((flags & static_cast<std::uint8_t>(~kKnownMetadataFlags)) != 0) {
            return failAfterMutation(duct::ErrorCode::InvalidData, "Unknown scene metadata flags");
        }

        auto entity = createdEntities[i];

        if ((flags & kFlagHasParent) != 0) {
            auto parentIdRes = ReadSceneEntityId(data, offset);
            if (parentIdRes.IsErr()) {
                return failAfterMutation(parentIdRes.GetError(),
                                         std::string(parentIdRes.GetMessage()));
            }
            auto parentId = parentIdRes.Unwrap();

            auto it = idToRecord.find(parentId);
            if (it == idToRecord.end()) {
                return failAfterMutation(duct::ErrorCode::InvalidData,
                                         "Parent SceneEntityId not found in scene");
            }

            auto setParentRes = sceneWorld.SetParent(entity, createdEntities[it->second]);
            if (setParentRes.IsErr()) {
                return failAfterMutation(setParentRes.GetError(),
                                         std::string(setParentRes.GetMessage()));
            }
        }

        if ((flags & kFlagHasName) != 0) {
            auto nameRes = ReadString(data, offset);
            if (nameRes.IsErr()) {
                return failAfterMutation(nameRes.GetError(), std::string(nameRes.GetMessage()));
            }
            auto setNameRes = sceneWorld.SetName(entity, nameRes.Unwrap());
            if (setNameRes.IsErr()) {
                return failAfterMutation(setNameRes.GetError(),
                                         std::string(setNameRes.GetMessage()));
            }
        }

        if ((flags & kFlagHasTag) != 0) {
            auto tagRes = ReadString(data, offset);
            if (tagRes.IsErr()) {
                return failAfterMutation(tagRes.GetError(), std::string(tagRes.GetMessage()));
            }
            auto setTagRes = sceneWorld.SetTag(entity, tagRes.Unwrap());
            if (setTagRes.IsErr()) {
                return failAfterMutation(setTagRes.GetError(), std::string(setTagRes.GetMessage()));
            }
        }

        if ((flags & kFlagHasMeshRenderer) != 0) {
            auto& mr = loadedMeshRenderers[i];
            auto addResult = world.AddComponent<MeshRenderer>(entity, std::move(mr));
            if (addResult.IsErr()) {
                return failAfterMutation(addResult.GetError(), std::string(addResult.GetMessage()));
            }
        }

        if ((flags & kFlagHasDirectionalLight) != 0) {
            auto& light = loadedDirectionalLights[i];
            auto addResult = world.AddComponent<DirectionalLight>(entity, std::move(light));
            if (addResult.IsErr()) {
                return failAfterMutation(addResult.GetError(), std::string(addResult.GetMessage()));
            }
        }

        if ((flags & kFlagHasEnvironment) != 0) {
            auto& environment = loadedEnvironments[i];
            auto addResult =
                world.AddComponent<EnvironmentComponent>(entity, std::move(environment));
            if (addResult.IsErr()) {
                return failAfterMutation(addResult.GetError(), std::string(addResult.GetMessage()));
            }
        }
    }

    // Reject trailing garbage
    if (offset != data.size()) {
        return failAfterMutation(duct::ErrorCode::InvalidData,
                                 "Trailing data after scene metadata");
    }

    // Rebuild indices for consistency
    auto rebuildRes = sceneWorld.RebuildIndices();
    if (rebuildRes.IsErr()) {
        return failAfterMutation(rebuildRes.GetError(), std::string(rebuildRes.GetMessage()));
    }

    return duct::Result<void>::Ok();
}

} // namespace duct::scene
