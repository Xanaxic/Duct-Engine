#pragma once

#include "engine/core/error/result.h"

#include <cstdint>

namespace duct::ecs {
class World;
} // namespace duct::ecs
namespace duct::jobs {
class JobSystem;
} // namespace duct::jobs
namespace duct::resource {
class AssetRegistry;
class ResourceRegistry;
} // namespace duct::resource

namespace duct::scene_renderer {

// View-frustum culling system. Each frame: resets all renderable entity RenderVisibility to true,
// collects world-space AABBs for entities with loaded meshes, runs parallel cull via
// JobSystem::ParallelFor, and writes results back to RenderVisibility components.
// Does not inherit ecs::System because its OnUpdate returns void with no Result propagation;
// matches SceneRenderer style instead.
class CullingSystem {
  public:
    CullingSystem(duct::ecs::World& world, const duct::resource::AssetRegistry& assetRegistry,
                  duct::resource::ResourceRegistry& resourceRegistry,
                  duct::jobs::JobSystem& jobSystem);

    CullingSystem(const CullingSystem&) = delete;
    auto operator=(const CullingSystem&) -> CullingSystem& = delete;

    auto Run() -> duct::Result<void>;

  private:
    duct::ecs::World* world_ = nullptr;
    const duct::resource::AssetRegistry* assetRegistry_ = nullptr;
    duct::resource::ResourceRegistry* resourceRegistry_ = nullptr;
    duct::jobs::JobSystem* jobSystem_ = nullptr;
    std::uint64_t generation_ = 0; // Incremented each Run(); stamped into every written component.
};

} // namespace duct::scene_renderer
