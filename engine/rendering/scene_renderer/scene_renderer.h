#pragma once

#include "draw_command.h"

#include "engine/core/error/result.h"
#include "engine/resource/resource_handle.h"

#include <vector>

namespace duct::ecs { class World; }
namespace duct::resource {
    class ResourceRegistry;
    class AssetRegistry;
    class MeshResource;
}
namespace duct::scene_renderer {

class GpuMeshCache;

class SceneRenderer {
public:
    SceneRenderer(duct::ecs::World& world,
                  duct::resource::ResourceRegistry& resourceRegistry,
                  const duct::resource::AssetRegistry& assetRegistry,
                  GpuMeshCache& meshCache);

    auto OnUpdate() -> duct::Result<void>;

    [[nodiscard]] auto GetDrawCommands() const -> const std::vector<DrawCommand>&;

private:
    duct::ecs::World* world_ = nullptr;
    duct::resource::ResourceRegistry* resourceRegistry_ = nullptr;
    const duct::resource::AssetRegistry* assetRegistry_ = nullptr;
    GpuMeshCache* meshCache_ = nullptr;
    std::vector<DrawCommand> drawCommands_;
};

} // namespace duct::scene_renderer
