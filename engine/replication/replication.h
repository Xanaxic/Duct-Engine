#pragma once

#include "engine/replication/announce.h"
#include "engine/replication/apply.h"
#include "engine/replication/capture.h"
#include "engine/replication/replication_component_set.h"
#include "engine/replication/replication_id_map.h"
#include "engine/replication/replication_schema.h"
#include "engine/replication/replication_system.h"
#include "engine/replication/replication_value_codec.h"
#include "engine/replication/replication_wire.h"
#include "engine/replication/snapshot.h"

/// Duct replication pilot module.
///
/// Owns reflection-driven host-to-client snapshot replication built on top of
/// duct_networking wire primitives. This module intentionally sits above
/// networking, scene, and ECS; replication logic must not be pulled down into
/// duct_networking.
namespace duct::replication {} // namespace duct::replication
