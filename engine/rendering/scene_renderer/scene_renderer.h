#pragma once

#include "draw_command.h"
#include "render_item_batch.h"
#include "render_metrics.h"

#include "engine/core/error/result.h"
#include "engine/resource/resource_handle.h"

#include <vector>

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
namespace duct::scene_renderer {

class GpuMeshCache;
class GpuTextureCache;
class GpuMaterialCache;

class SceneRenderer {
  public:
    SceneRenderer(duct::ecs::World& world, duct::resource::ResourceRegistry& resourceRegistry,
                  const duct::resource::AssetRegistry& assetRegistry, GpuMeshCache& meshCache,
                  GpuTextureCache& textureCache, GpuMaterialCache& materialCache);

    auto OnUpdate() -> duct::Result<void>;

    [[nodiscard]] auto GetRenderItemBatch() const -> const RenderItemBatch&;
    [[nodiscard]] auto GetVisibilitySet() const -> const VisibilitySet&;

    // Migration-only accessor for the current scene preview renderer. Product RF-05+
    // pipelines must consume GetRenderItemBatch()/GetVisibilitySet() instead.
    [[nodiscard]] auto GetMigrationDrawCommands() const -> const std::vector<DrawCommand>&;

    [[nodiscard]] auto GetFrameMetrics() const -> const RenderMetrics&;

  private:
    duct::ecs::World* world_ = nullptr;
    duct::resource::ResourceRegistry* resourceRegistry_ = nullptr;
    const duct::resource::AssetRegistry* assetRegistry_ = nullptr;
    GpuMeshCache* meshCache_ = nullptr;
    GpuTextureCache* textureCache_ = nullptr;
    GpuMaterialCache* materialCache_ = nullptr;
    RenderItemBatch renderItemBatch_;
    std::vector<DrawCommand> drawCommands_;
    std::uint64_t extractionFrameSerial_ = 0;
    RenderMetrics metrics_{};
};

} // namespace duct::scene_renderer
