#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace duct::core {
class TypeRegistry;
} // namespace duct::core

namespace duct::scene {

// On-disk scene format version. v6 uses self-describing component records;
// v5 files are not readable (no migration).
inline constexpr std::uint32_t kSceneFormatVersion = 6;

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
struct SceneLoadReport {
    std::uint32_t entityCount = 0;
    std::vector<UnknownComponentReport> unknownComponents{};

    [[nodiscard]] auto HasUnknownComponents() const noexcept -> bool {
        return !unknownComponents.empty();
    }
};

class SceneWorld;

class SceneSerializer {
  public:
    explicit SceneSerializer(duct::core::TypeRegistry& registry);

    [[nodiscard]] auto Save(const SceneWorld& sceneWorld) const
        -> duct::Result<std::vector<std::byte>>;
    [[nodiscard]] auto Load(SceneWorld& sceneWorld, std::span<const std::byte> data) const
        -> duct::Result<SceneLoadReport>;

  private:
    duct::core::TypeRegistry* registry_ = nullptr;
};

} // namespace duct::scene
