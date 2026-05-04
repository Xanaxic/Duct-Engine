#include "render_camera_system.h"
#include "render_camera.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/transform.h"
#include "engine/core/log/log.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/quat.h"

namespace duct::scene_renderer {

static constexpr log::Category kLogCategory{"RenderCamera"};

RenderCameraSystem::RenderCameraSystem(duct::ecs::World& world)
    : duct::ecs::System(world) {}

void RenderCameraSystem::OnUpdate() {
    // Read viewport singleton (default 16:9 if missing).
    float aspect = 16.0F / 9.0F;
    auto vpResult = world_.GetSingleton<RenderViewport>();
    if (vpResult.IsOk()) {
        aspect = vpResult.Unwrap().get().aspect;
    }

    // Write default identity view data first (will be overwritten if camera found).
    RenderViewData viewData{};

    // Find first active entity with RenderCamera + LocalToWorld.
    bool foundCamera = false;
    world_.ForEachEntityWith<RenderCamera, duct::scene::LocalToWorld>(
        [&](duct::ecs::EntityHandle /*entity*/, RenderCamera& camera,
            const duct::scene::LocalToWorld& ltw) {
            if (foundCamera || !camera.active) return;

            const auto position = ltw.matrix.GetTranslation();
            const auto rotation = ltw.matrix.GetRotation();

            // Derive forward/up from rotation.
            const auto forward = rotation.RotateVector(duct::math::float3{0.0F, 0.0F, -1.0F});
            const auto up = rotation.RotateVector(duct::math::float3{0.0F, 1.0F, 0.0F});

            // Build view matrix.
            const auto center = position + forward;
            auto viewResult = duct::math::float4x4::TryLookAt(position, center, up);
            if (viewResult.IsErr()) {
                DUCT_LOG_WARN(kLogCategory, "TryLookAt failed for camera entity");
                return;
            }

            // Build projection matrix.
            auto projResult = duct::math::float4x4::TryPerspective(
                camera.fovY, aspect, camera.nearPlane, camera.farPlane);
            if (projResult.IsErr()) {
                DUCT_LOG_WARN(kLogCategory,
                             "TryPerspective failed: FOV=%.2f aspect=%.2f near=%.2f far=%.2f",
                             camera.fovY, aspect, camera.nearPlane, camera.farPlane);
                return;
            }

            viewData.viewMatrix = std::move(viewResult).Unwrap();
            viewData.projectionMatrix = std::move(projResult).Unwrap();
            viewData.viewProjectionMatrix = viewData.projectionMatrix * viewData.viewMatrix;
            viewData.cameraPosition = position;
            foundCamera = true;
        });

    if (!foundCamera) {
        DUCT_LOG_DEBUG(kLogCategory, "No active camera found, using identity view data");
    }

    world_.SetSingleton<RenderViewData>(viewData);
}

} // namespace duct::scene_renderer
