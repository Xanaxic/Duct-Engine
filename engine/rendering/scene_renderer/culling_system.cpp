#include "culling_system.h"

#include "culling_types.h"
#include "loaded_mesh_resolver.h"
#include "loaded_resource_policy.h"
#include "render_camera.h"

#include "engine/core/math/geometry.h"
#include "engine/ecs/world.h"
#include "engine/jobs/jobs.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/render_visibility.h"
#include "engine/scene/components/transform.h"

#include <cstdint>
#include <vector>

namespace {

[[nodiscard]] auto AabbVisible(const duct::math::AABB& aabb,
                               const duct::math::Frustum& frustum) noexcept -> bool {
    for (const auto& plane : frustum.planes) {
        const duct::math::float3 positive{
            plane.normal.x >= 0.0F ? aabb.max.x : aabb.min.x,
            plane.normal.y >= 0.0F ? aabb.max.y : aabb.min.y,
            plane.normal.z >= 0.0F ? aabb.max.z : aabb.min.z,
        };
        if (duct::math::SignedDistance(plane, positive) < 0.0F) {
            return false;
        }
    }
    return true;
}

} // namespace

namespace duct::scene_renderer {

CullingSystem::CullingSystem(duct::ecs::World& world,
                             const duct::resource::AssetRegistry& assetRegistry,
                             duct::resource::ResourceRegistry& resourceRegistry,
                             duct::jobs::JobSystem& jobSystem)
    : world_(&world), assetRegistry_(&assetRegistry), resourceRegistry_(&resourceRegistry),
      jobSystem_(&jobSystem) {}

auto CullingSystem::Run() -> duct::Result<void> {
    // Advance generation so stale RenderVisibility from prior frames can be detected.
    ++generation_;

    // Phase 0 (main thread): reset all MeshRenderer entities to visible=true for this frame.
    duct::Result<void> resetError = duct::Result<void>::Ok();
    world_->ForEachEntityWith<scene::MeshRenderer>(
        [&](ecs::EntityHandle e, scene::MeshRenderer&) {
            auto* vis = world_->TryGetComponent<scene::RenderVisibility>(e);
            if (vis == nullptr) {
                auto add = world_->AddComponent<scene::RenderVisibility>(e);
                if (add.IsErr()) {
                    if (resetError.IsOk()) {
                        resetError = duct::Result<void>::Err(add.GetError(),
                                                             std::string(add.GetMessage()));
                    }
                } else {
                    vis = &add.Unwrap().get();
                }
            }
            if (vis != nullptr) {
                vis->visibleThisFrame = true;
                vis->cullingGeneration = generation_;
            }
        });
    if (resetError.IsErr()) {
        return resetError;
    }

    // Phase 1 (main thread): read camera singleton.
    auto viewResult = world_->GetSingleton<RenderViewData>();
    if (viewResult.IsErr()) {
        return duct::Result<void>::Ok(); // No camera: all entities remain visible (conservative).
    }
    const auto& view = viewResult.Unwrap().get();
    if (!view.hasActiveCamera) {
        return duct::Result<void>::Ok(); // Same: conservative visibility.
    }

    // Phase 2: build frustum from view-projection matrix.
    const auto frustum = duct::math::BuildFrustumFromViewProjection(view.viewProjectionMatrix);

    // Phase 3 (main thread): collect candidates with valid loaded mesh and LocalToWorld.
    std::vector<duct::math::AABB> bounds;
    std::vector<ecs::EntityHandle> entities;
    duct::Result<void> gatherError = duct::Result<void>::Ok();
    world_->ForEachEntityWith<scene::MeshRenderer, scene::LocalToWorld>(
        [&](ecs::EntityHandle e, scene::MeshRenderer& mr, scene::LocalToWorld& ltw) {
            if (gatherError.IsErr()) {
                return;
            }
            if (mr.meshRef.IsNull()) {
                return; // No ref: keep default visible=true, skip cull.
            }
            auto meshResolve = FindLoadedMeshResource<resource::MeshResource>(
                mr.meshRef, *assetRegistry_, *resourceRegistry_);
            if (meshResolve.IsErr()) {
                if (IsOptionalResourceMissing(meshResolve.GetError())) {
                    return; // Not loaded yet: keep visible=true.
                }
                gatherError = duct::Result<void>::Err(meshResolve.GetError(),
                                                      std::string(meshResolve.GetMessage()));
                return;
            }
            auto handle = std::move(meshResolve).Unwrap();
            auto meshGet = resourceRegistry_->Get<resource::MeshResource>(handle);
            if (meshGet.IsErr()) {
                if (IsOptionalResourceMissing(meshGet.GetError())) {
                    return;
                }
                gatherError = duct::Result<void>::Err(meshGet.GetError(),
                                                      std::string(meshGet.GetMessage()));
                return;
            }
            const auto& mesh = meshGet.Unwrap().get();
            bounds.push_back(duct::math::TransformAABB(ltw.matrix, mesh.GetBoundingBox()));
            entities.push_back(e);
        });
    if (gatherError.IsErr()) {
        return gatherError;
    }
    if (bounds.empty()) {
        return duct::Result<void>::Ok();
    }

    // Phase 4: parallel frustum cull over POD arrays — no ECS or resource access inside body.
    std::vector<std::uint8_t> mask(bounds.size(), 1);
    jobs::ParallelForDesc desc;
    desc.count = static_cast<std::uint32_t>(bounds.size());
    desc.grainSize = 64;
    desc.debugName = "FrustumCull";
    const auto* boundsData = bounds.data();
    auto* maskData = mask.data();
    desc.body = [boundsData, maskData, frustum](jobs::JobContext&, std::uint32_t begin,
                                                std::uint32_t end) {
        for (std::uint32_t i = begin; i < end; ++i) {
            maskData[i] = AabbVisible(boundsData[i], frustum) ? 1 : 0;
        }
    };
    auto submit = jobSystem_->ParallelFor(std::move(desc));
    if (submit.IsErr()) {
        return duct::Result<void>::Err(submit.GetError(), std::string(submit.GetMessage()));
    }
    auto waitResult = jobSystem_->Wait(submit.Unwrap());
    if (waitResult.IsErr()) {
        return waitResult;
    }

    // Phase 5 (main thread): write visibility results back to components.
    // The cullingGeneration field was already stamped in phase 0; only update visibleThisFrame here.
    for (std::size_t i = 0; i < entities.size(); ++i) {
        auto* vis = world_->TryGetComponent<scene::RenderVisibility>(entities[i]);
        if (vis != nullptr) {
            vis->visibleThisFrame = (mask[i] != 0);
        }
    }

    // Publish the current generation so SceneRenderer can validate component freshness.
    world_->SetSingleton<CullingFrameState>(CullingFrameState{.currentGeneration = generation_});

    return duct::Result<void>::Ok();
}

} // namespace duct::scene_renderer
