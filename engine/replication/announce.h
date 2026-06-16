#pragma once

#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/error/result.h"
#include "engine/networking/network_ids.h"
#include "engine/replication/replication_id_map.h"
#include "engine/scene/scene_world.h"

#include <cstddef>
#include <span>
#include <vector>

namespace duct::replication {

struct AnnounceEntry {
    networking::NetworkEntityId networkId;
    core::SceneEntityId sceneId;
};

/// Encode an announce control packet:
/// Header(Announce), u32 entryCount, then `(NetworkEntityId, SceneEntityId)*`.
[[nodiscard]] auto EncodeAnnounce(std::span<const AnnounceEntry> entries)
    -> Result<std::vector<std::byte>>;

[[nodiscard]] auto DecodeAnnounce(std::span<const std::byte> bytes)
    -> Result<std::vector<AnnounceEntry>>;

/// Apply an announce packet by resolving SceneEntityId to this peer's local
/// EntityHandle and inserting NetworkEntityId -> EntityHandle mappings.
[[nodiscard]] auto ApplyAnnounce(std::span<const std::byte> bytes,
                                 scene::SceneWorld& clientSceneWorld,
                                 ReplicationIdMap& idMap) -> Result<void>;

} // namespace duct::replication
