#pragma once

#include "engine/core/error/result.h"
#include "engine/ecs/world.h"
#include "engine/replication/replication_component_set.h"
#include "engine/replication/replication_id_map.h"
#include "engine/replication/replication_schema.h"

#include <cstddef>
#include <span>

namespace duct::replication {

/// Decode and apply a snapshot packet to the client world.
///
/// Transform writes are followed by scene::MarkTransformDirty so the render
/// domain recomputes LocalToWorld from the replicated local Transform.
[[nodiscard]] auto ApplySnapshot(std::span<const std::byte> bytes,
                                 ecs::World& clientWorld,
                                 const ReplicationSchema& schema,
                                 const ReplicationComponentSet& componentSet,
                                 const ReplicationIdMap& idMap) -> Result<void>;

} // namespace duct::replication
