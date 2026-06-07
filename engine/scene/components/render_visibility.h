#pragma once

#include <cstdint>

namespace duct::scene {

// Per-entity visibility result written by CullingSystem each frame.
//
// visibleThisFrame: set false when the entity's AABB is outside the view frustum.
// Defaults true so entities without this component are visible (conservative).
//
// cullingGeneration: the CullingSystem generation counter value at the time this
// component was last written. SceneRenderer only trusts visibleThisFrame when it
// matches the current CullingGeneration singleton value; stale components are
// treated as visible (conservative fallback).
//
// Distinct from MeshRenderer.visible (author/editor toggle): the final render
// requires both MeshRenderer.visible && (stale-or-visible).
struct RenderVisibility {
    bool visibleThisFrame = true;
    std::uint64_t cullingGeneration = 0;
};

} // namespace duct::scene
