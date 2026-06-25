#pragma once

// Transform matrix helpers for explicit parent-world composition.
//
// ComposeWorldMatrix / DecomposeWorldMatrixToLocal — explicit parentWorld API.
//
// These helpers encode the parent-matrix rule from spec §3.0 P4 / §15.5:
//   - ComposeWorldMatrix(local, parentWorld)    : local TRS → world matrix.
//   - DecomposeWorldMatrixToLocal(world, parentWorld) : world matrix → local TRS.
//
// parentWorld freshness rule (spec §2.4):
//   The caller MUST read parentWorld from a scene::LocalToWorld component only
//   AFTER ComputeWorldTransforms has run for the current frame.  If the parent's
//   TransformDirty has not yet been cleared (i.e. the parent LocalToWorld is
//   stale), reading it and passing it here will produce incorrect results.
//   Callers that cannot guarantee freshness must defer until ComputeWorldTransforms
//   has completed, or pass float4x4::Identity() for root entities.

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/scene/components/transform.h"

namespace duct::scene {

/// Compose a world matrix from a local TRS transform and the parent's world
/// matrix.  For root entities (no parent) pass duct::math::float4x4::Identity().
///
/// Internally builds the local matrix via duct::math::float4x4::TRS(), then
/// left-multiplies by parentWorld: worldMatrix = parentWorld * localMatrix.
///
/// Returns Err only if the internal TRS call fails (which in practice should
/// never happen for finite, non-NaN inputs).
[[nodiscard]] auto ComposeWorldMatrix(const Transform& localTransform,
                                      const duct::math::float4x4& parentWorld)
    -> Result<duct::math::float4x4>;

/// Decompose a world matrix back to a local TRS transform given the parent's
/// world matrix.  For root entities (no parent) pass duct::math::float4x4::Identity().
///
/// Internally: localMatrix = parentWorld⁻¹ * worldMatrix, then TryDecompose().
/// Returns Err when:
///   - parentWorld is singular (cannot invert).
///   - The resulting local matrix contains shear or reflection (indicates the
///     gizmo produced a non-TRS world matrix — not supported).
[[nodiscard]] auto DecomposeWorldMatrixToLocal(const duct::math::float4x4& worldMatrix,
                                               const duct::math::float4x4& parentWorld)
    -> Result<Transform>;

} // namespace duct::scene
