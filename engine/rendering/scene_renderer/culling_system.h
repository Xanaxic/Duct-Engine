#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/scene_renderer/culling_types.h"
#include "engine/rendering/scene_renderer/render_camera.h"

#include <cstdint>
#include <span>

namespace duct::jobs {
class JobSystem;
} // namespace duct::jobs

namespace duct::scene_renderer {

// View-local CPU frustum culling. Callers pass this-frame camera data and CPU AABBs; the
// result is an owning classification and is never written back to ECS.
class CullingSystem {
  public:
    explicit CullingSystem(duct::jobs::JobSystem& jobSystem);

    CullingSystem(const CullingSystem&) = delete;
    auto operator=(const CullingSystem&) -> CullingSystem& = delete;

    auto Run(const RenderViewData& view, std::span<const CullingCandidate> candidates)
        -> duct::Result<ViewCullingResult>;

  private:
    duct::jobs::JobSystem* jobSystem_ = nullptr;
    std::uint64_t generation_ = 0;
};

} // namespace duct::scene_renderer
