#include "scene_renderer.h"

#include "draw_command.h"
#include "gpu_mesh_cache.h"
#include "loaded_mesh_resolver.h"
#include "render_camera.h"

#include "engine/core/log/log.h"
#include "engine/ecs/world.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_ref.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"

#include <string>

namespace duct::scene_renderer {

static constexpr duct::log::Category kLogCategory{"SceneRenderer"};

SceneRenderer::SceneRenderer(duct::ecs::World& world,
                             duct::resource::ResourceRegistry& resourceRegistry,
                             const duct::resource::AssetRegistry& assetRegistry,
                             GpuMeshCache& meshCache)
    : world_(&world)
    , resourceRegistry_(&resourceRegistry)
    , assetRegistry_(&assetRegistry)
    , meshCache_(&meshCache) {}

auto SceneRenderer::OnUpdate() -> duct::Result<void> {
    drawCommands_.clear();

    // Read RenderViewData singleton.
    auto viewDataResult = world_->GetSingleton<RenderViewData>();
    if (viewDataResult.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "No RenderViewData singleton -- run RenderCameraSystem first");
        return duct::Result<void>::Ok(); // Produce zero draw commands
    }
    const auto& viewData = viewDataResult.Unwrap().get();
    const auto& viewProjection = viewData.viewProjectionMatrix;

    world_->ForEachEntityWith<duct::scene::MeshRenderer, duct::scene::LocalToWorld>(
        [&](duct::ecs::EntityHandle /*entity*/,
            const duct::scene::MeshRenderer& meshRenderer,
            const duct::scene::LocalToWorld& ltw) {

            // Skip invisible.
            if (!meshRenderer.visible) return;

            // Null refs are a valid state (e.g., default-constructed MeshRenderer). Skip quietly.
            if (meshRenderer.meshRef.IsNull()) return;

            // Resolve mesh via FindLoaded-only helper.
            auto resolveResult = FindLoadedMeshResource<duct::resource::MeshResource>(
                meshRenderer.meshRef, *assetRegistry_, *resourceRegistry_);
            if (resolveResult.IsErr()) {
                DUCT_LOG_WARN(kLogCategory, "Mesh resolve failed: %s",
                             std::string(resolveResult.GetMessage()).c_str());
                return;
            }
            auto meshHandle = std::move(resolveResult).Unwrap();

            // Get mesh resource.
            auto meshResult = resourceRegistry_->Get<duct::resource::MeshResource>(meshHandle);
            if (meshResult.IsErr()) {
                DUCT_LOG_WARN(kLogCategory, "Failed to get MeshResource: %s",
                             std::string(meshResult.GetMessage()).c_str());
                return;
            }
            auto& mesh = meshResult.Unwrap().get();

            // Get or upload GPU buffers.
            auto buffersResult = meshCache_->GetOrUpload(meshHandle, mesh);
            if (buffersResult.IsErr()) {
                DUCT_LOG_WARN(kLogCategory, "Failed to upload mesh buffers: %s",
                             std::string(buffersResult.GetMessage()).c_str());
                return;
            }
            const auto& buffers = buffersResult.Unwrap().get();

            // Compute MVP.
            const auto mvp = viewProjection * ltw.matrix;

            // Generate draw commands for each submesh.
            for (const auto& subMesh : mesh.GetSubMeshes()) {
                DrawCommand cmd;
                cmd.vertexBuffer = buffers.vertexBuffer;
                cmd.indexBuffer = buffers.indexBuffer;
                cmd.firstIndex = subMesh.indexOffset;
                cmd.indexCount = subMesh.indexCount;
                cmd.vertexOffset = 0;
                cmd.modelViewProjection = mvp;
                cmd.materialSlot = subMesh.materialSlot;

                if (cmd.indexCount == 0) {
                    DUCT_LOG_WARN(kLogCategory, "SubMesh has indexCount=0, skipping");
                    continue;
                }
                drawCommands_.push_back(cmd);
            }
        });

    return duct::Result<void>::Ok();
}

auto SceneRenderer::GetDrawCommands() const -> const std::vector<DrawCommand>& {
    return drawCommands_;
}

} // namespace duct::scene_renderer
