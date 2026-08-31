#pragma once

#include "engine/core/identity/scene_entity_id.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace duct::scene {

/// One opaque unknown-component record held verbatim from a scene file. The
/// payload bytes are byte-for-byte identical to the file content and are never
/// reinterpreted or upgraded.
struct UnknownComponentRecord {
    std::uint64_t typeHash = 0;
    std::uint32_t schemaVersion = 0;
    std::vector<std::byte> payload{};
};

/// World singleton holding unknown-component records keyed by SceneEntityId.
/// Rides inside the ECS World so World move-assign (scene switching) carries
/// it automatically. Only SceneWorld and SceneSerializer touch it; public
/// queries go through SceneWorld::HasUnknownComponents /
/// SceneWorld::GetUnknownComponents.
struct SceneUnknownComponentStore {
    std::unordered_map<duct::core::SceneEntityId, std::vector<UnknownComponentRecord>,
                       duct::core::SceneEntityIdHash>
        byEntity{};
};

} // namespace duct::scene
