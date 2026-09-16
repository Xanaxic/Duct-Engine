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
/// Apply is staged in two phases. Every entity/component is first resolved and
/// decoded into staging (id map lookup, schema match, payload decode, component
/// lookup, Transform dirty-target validation). That resolve/decode phase is
/// atomic at packet granularity: a failure there leaves the client world
/// unchanged — no half-applied earlier entities or components.
///
/// Only a fully resolved packet reaches the commit phase, which writes the
/// staged values and then marks Transform entities dirty via
/// scene::MarkTransformDirty so the render domain recomputes LocalToWorld from
/// the replicated local Transform. Commit failures are not covered by the
/// packet-level guarantee: the staged value writes cannot fail on the current
/// pilot path, and the dirty-target precondition was already validated during
/// staging, so the commit boundary is expected to succeed rather than guarded.
[[nodiscard]] auto ApplySnapshot(std::span<const std::byte> bytes, ecs::World& clientWorld,
                                 const Schema& schema, const ComponentSet& componentSet,
                                 const IdMap& idMap) -> Result<void>;

} // namespace duct::replication
