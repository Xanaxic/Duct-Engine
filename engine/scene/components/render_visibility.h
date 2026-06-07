#pragma once

namespace duct::scene {

// Per-entity visibility result written by CullingSystem each frame.
// Distinct from MeshRenderer.visible (author/editor toggle): the final render
// requires both MeshRenderer.visible && visibleThisFrame.
// Defaults to true so entities without this component, or when CullingSystem
// is not running, are visible by default (conservative correctness).
struct RenderVisibility {
    bool visibleThisFrame = true;
};

} // namespace duct::scene
