#pragma once

#include "engine/core/error/result.h"
#include "engine/ecs/world.h"
#include "engine/networking/network_ids.h"
#include "engine/replication/replication_component_set.h"
#include "engine/replication/replication_id_map.h"
#include "engine/replication/replication_schema.h"
#include "engine/replication/snapshot.h"

namespace duct::replication {

/// Capture a full replicated snapshot from the authoritative world.
///
/// The returned payload is not encoded yet. Each entity/component/property block
/// is derived from ReplicationSchema and ReplicationComponentSet; no component
/// type is hardcoded here.
[[nodiscard]] auto CaptureSnapshot(const ecs::World& world,
                                   const ReplicationSchema& schema,
                                   const ReplicationComponentSet& componentSet,
                                   const ReplicationIdMap& idMap,
                                   networking::NetworkTick tick) -> Result<SnapshotPayload>;

} // namespace duct::replication
