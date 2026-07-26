#pragma once

#include "render_item_batch.h"
#include "render_metrics.h"

#include "engine/core/error/result.h"
#include "engine/resource/resource_handle.h"

namespace duct::ecs {
class World;
}
namespace duct::resource {
class ResourceRegistry;
class AssetRegistry;
class MaterialResource;
class MeshResource;
class TextureResource;
} // namespace duct::resource
namespace duct::render_residency {
class RenderResidencyManager;
class RenderResidencyUploadTransaction;
} // namespace duct::render_residency
namespace duct::scene_renderer {

class SceneRenderer {
  public:
    SceneRenderer(duct::ecs::World& world, duct::resource::ResourceRegistry& resourceRegistry,
                  const duct::resource::AssetRegistry& assetRegistry,
                  duct::render_residency::RenderResidencyManager& residency);

    auto OnUpdate(duct::render_residency::RenderResidencyUploadTransaction* transaction = nullptr)
        -> duct::Result<void>;

    [[nodiscard]] auto GetRenderItemBatch() const -> const RenderItemBatch&;
    [[nodiscard]] auto GetVisibilitySet() const -> const VisibilitySet&;

    [[nodiscard]] auto GetFrameMetrics() const -> const RenderMetrics&;

  private:
    duct::ecs::World* world_ = nullptr;
    duct::resource::ResourceRegistry* resourceRegistry_ = nullptr;
    const duct::resource::AssetRegistry* assetRegistry_ = nullptr;
    duct::render_residency::RenderResidencyManager* residency_ = nullptr;
    RenderItemBatch renderItemBatch_;
    std::uint64_t extractionFrameSerial_ = 0;
    RenderMetrics metrics_{};
};

} // namespace duct::scene_renderer
