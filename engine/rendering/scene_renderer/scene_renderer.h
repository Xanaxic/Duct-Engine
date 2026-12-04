#pragma once

#include "culling_types.h"
#include "render_camera.h"
#include "render_item_batch.h"
#include "render_metrics.h"

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"

#include <cstdint>
#include <unordered_set>

namespace duct::ecs {
class World;
}
namespace duct::resource {
class Registry;
class AssetRegistry;
} // namespace duct::resource
namespace duct::scene {
struct LightmapSet;
} // namespace duct::scene
namespace duct::scene_renderer {

class SceneRenderer {
  public:
    SceneRenderer(duct::ecs::World& world, duct::resource::Registry& resourceRegistry,
                  const duct::resource::AssetRegistry& assetRegistry);

    auto OnUpdate(const RenderViewData& view, const ViewCullingResult& culling,
                  const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>*
                      hiddenSceneEntityIds = nullptr,
                  bool collectShadowCasters = false, const scene::LightmapSet* lightmaps = nullptr,
                  const math::AABB* oceanContact = nullptr) -> duct::Result<void>;

    [[nodiscard]] auto GetRenderItemBatch() const -> const RenderItemBatch&;
    [[nodiscard]] auto TakeRenderItemBatch() -> RenderItemBatch;
    // Transfer storage back after every borrow of this batch has expired. Copies remain
    // independent.
    void RecycleRenderItemBatch(RenderItemBatch batch) noexcept;
    [[nodiscard]] auto GetVisibilitySet() const -> const VisibilitySet&;

    [[nodiscard]] auto GetFrameMetrics() const -> const RenderMetrics&;

  private:
    duct::ecs::World* world_ = nullptr;
    duct::resource::Registry* resourceRegistry_ = nullptr;
    const duct::resource::AssetRegistry* assetRegistry_ = nullptr;
    RenderItemBatch renderItemBatch_;
    std::uint64_t extractionFrameSerial_ = 0;
    RenderMetrics metrics_{};
};

} // namespace duct::scene_renderer
