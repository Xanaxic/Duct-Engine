#pragma once

#include <cstdint>

namespace duct::scene_renderer {

// ECS world singleton written by CullingSystem::Run() each frame.
// SceneRenderer reads this to validate whether a RenderVisibility component
// was written in the current culling pass. If the singleton is absent, or if
// a component's cullingGeneration does not match currentGeneration, the
// component is treated as stale and the entity is rendered (conservative).
struct CullingFrameState {
    std::uint64_t currentGeneration = 0;
};

} // namespace duct::scene_renderer
