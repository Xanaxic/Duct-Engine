#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace duct::core {
class TypeRegistry;
} // namespace duct::core

namespace duct::scene {

// On-disk scene format version. v6 uses self-describing component records;
// v5 files are not readable (no migration).
inline constexpr std::uint32_t kSceneFormatVersion = 10;

/// One unknown-component aggregate surfaced by Load, keyed by
/// (typeHash, schemaVersion). Payload bytes stay in the scene's unknown store
/// and are written back verbatim on Save.
struct UnknownComponentReport {
    std::uint64_t typeHash = 0;
    std::uint32_t schemaVersion = 0;
    std::uint32_t count = 0;
    std::vector<duct::core::SceneEntityId> entities{};
};

/// Successful Load payload. Unknown components are reported here rather than
/// failing the load or going silent.
struct LoadReport {
    std::uint32_t entityCount = 0;
    std::vector<UnknownComponentReport> unknownComponents{};
    std::uint32_t migratedIrradianceVolumes = 0;

    [[nodiscard]] auto HasUnknownComponents() const noexcept -> bool {
        return !unknownComponents.empty();
    }
};

// Read-only metadata directory; no component decoding, resource loads or World creation.
struct EntityName {
    core::SceneEntityId id{};
    core::SceneEntityId parentId{};
    std::string name;
};

// Validates the current header, identity table and metadata envelope only.
[[nodiscard]] auto ReadEntityNames(std::span<const std::byte> data)
    -> Result<std::vector<EntityName>>;

class World;

class Serializer {
  public:
    explicit Serializer(duct::core::TypeRegistry& registry);

    [[nodiscard]] auto Save(const World& sceneWorld) const -> duct::Result<std::vector<std::byte>>;
    [[nodiscard]] auto Load(World& sceneWorld, std::span<const std::byte> data) const
        -> duct::Result<LoadReport>;

    // Editor/import boundary only. Upgrades the two historical IrradianceVolume schema-1
    // layouts in memory; Save writes schema 2. Runtime Load keeps exact-schema semantics.
    [[nodiscard]] auto LoadForEditing(World& sceneWorld, std::span<const std::byte> data) const
        -> duct::Result<LoadReport>;

  private:
    [[nodiscard]] auto LoadImpl(World& sceneWorld, std::span<const std::byte> data,
                                bool migrateIrradianceVolumes) const -> duct::Result<LoadReport>;
    duct::core::TypeRegistry* registry_ = nullptr;
};

} // namespace duct::scene
