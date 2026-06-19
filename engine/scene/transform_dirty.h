#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/entity_handle.h"

namespace duct::ecs {
class World;
} // namespace duct::ecs

namespace duct::scene {

/// Mark `entity`'s transform dirty: set its TransformDirty::value = true and
/// enqueue it in the TransformDirtyQueue singleton so ComputeWorldTransforms
/// re-flushes LocalToWorld next render pass. THE single source of truth for the
/// dirty protocol — SceneWorld::MarkTransformDirty and simulation systems
/// (e.g. VelocityIntegrator) both call this; neither re-implements queueing.
///
/// Require semantics (unchanged from the prior SceneWorld-private impl):
///   * invalid/stale entity                 -> Err(EntityNotFound)
///   * entity lacks TransformDirty component -> Err(ComponentRequired)
///   * TransformDirtyQueue singleton absent  -> Err(ComponentRequired)
/// This function never implicitly creates the component or singleton — callers
/// that own scene construction (SceneWorld) establish them up front.
[[nodiscard]] auto ValidateTransformDirtyTarget(ecs::World& world, ecs::EntityHandle entity)
    -> Result<void>;

[[nodiscard]] auto MarkTransformDirty(ecs::World& world, ecs::EntityHandle entity) -> Result<void>;

} // namespace duct::scene
