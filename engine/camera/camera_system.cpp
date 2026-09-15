#include "camera_system.h"
#include "camera_component.h"
#include "engine/core/log/log.h"
#include "engine/core/math/constants.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/quat.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/camera_view.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/viewport.h"

#include <cmath>
#include <optional>
#include <string>
#include <utility>

namespace duct::camera {

static constexpr log::Category kLogCategory{"CameraSystem"};

CameraSystem::CameraSystem(duct::ecs::World& world) : duct::ecs::System(world) {}

auto CameraSystem::DeclareAccess() const -> duct::ecs::SystemAccess {
    // Reads active cameras and their world transform plus the viewport aspect
    // (a resource singleton); writes the resolved camera view as a resource.
    return duct::ecs::SystemAccess{}
        .Reads<CameraComponent>()
        .Reads<duct::scene::LocalToWorld>()
        .ReadsResource<duct::scene::Viewport>()
        .WritesResource<duct::scene::CameraView>();
}

void CameraSystem::OnUpdate() {
    // Read viewport singleton (default 16:9 if missing).
    float aspect = 16.0F / 9.0F;
    auto vpResult = world_.GetSingleton<duct::scene::Viewport>();
    if (vpResult.IsOk()) {
        aspect = vpResult.Unwrap().get().aspectRatio;
    }
    if (!std::isfinite(aspect) || aspect <= 0.0F) {
        DUCT_LOG_WARN(kLogCategory, "Invalid SceneViewport aspect ratio %.2f",
                      static_cast<double>(aspect));
        world_.SetSingleton<duct::scene::CameraView>(duct::scene::CameraView{});
        return;
    }

    // Select the best valid active camera without allocating per frame.
    struct Candidate {
        duct::ecs::EntityHandle entity;
        std::int32_t priority;
        ProjectionType projection;
        float fovY;
        float nearPlane;
        float farPlane;
        float orthoSize;
        duct::math::float3 position;
        duct::math::Quat rotation;
    };

    std::optional<Candidate> bestCandidate;

    world_.ForEachEntityWith<CameraComponent,
                             duct::scene::LocalToWorld>([&](duct::ecs::EntityHandle entity,
                                                            CameraComponent& camera,
                                                            const duct::scene::LocalToWorld& ltw) {
        if (!camera.active)
            return;

        // Validate projection parameters.
        if (camera.projection == ProjectionType::Perspective) {
            const bool fovInvalid = !std::isfinite(camera.fovY) || camera.fovY <= 0.0F ||
                                    camera.fovY >= duct::math::kPi;
            if (fovInvalid) {
                DUCT_LOG_WARN(kLogCategory, "Camera entity %u: invalid FOV %.2f, skipping",
                              entity.index, static_cast<double>(camera.fovY));
                return;
            }
            if (!std::isfinite(camera.nearPlane) || camera.nearPlane <= duct::math::kEpsilon) {
                DUCT_LOG_WARN(kLogCategory, "Camera entity %u: invalid nearPlane %.6g, skipping",
                              entity.index, static_cast<double>(camera.nearPlane));
                return;
            }
            if (!std::isfinite(camera.farPlane) || camera.farPlane <= camera.nearPlane) {
                DUCT_LOG_WARN(kLogCategory,
                              "Camera entity %u: invalid farPlane %.2f (near=%.6g), skipping",
                              entity.index, static_cast<double>(camera.farPlane),
                              static_cast<double>(camera.nearPlane));
                return;
            }
        } else {
            // Orthographic: validate near/far.
            if (!std::isfinite(camera.nearPlane) || !std::isfinite(camera.farPlane) ||
                camera.farPlane <= camera.nearPlane) {
                DUCT_LOG_WARN(
                    kLogCategory,
                    "Camera entity %u: invalid near/far for ortho (near=%.6g, far=%.2f), skipping",
                    entity.index, static_cast<double>(camera.nearPlane),
                    static_cast<double>(camera.farPlane));
                return;
            }
            if (!std::isfinite(camera.orthoSize) || camera.orthoSize <= 0.0F) {
                DUCT_LOG_WARN(kLogCategory, "Camera entity %u: invalid orthoSize %.2f, skipping",
                              entity.index, static_cast<double>(camera.orthoSize));
                return;
            }
        }

        auto decomposeResult = ltw.matrix.TryDecompose();
        if (decomposeResult.IsErr()) {
            DUCT_LOG_WARN(kLogCategory,
                          "Camera entity %u: world transform cannot be decomposed, skipping",
                          entity.index);
            return;
        }

        Candidate candidate{
            .entity = entity,
            .priority = camera.priority,
            .projection = camera.projection,
            .fovY = camera.fovY,
            .nearPlane = camera.nearPlane,
            .farPlane = camera.farPlane,
            .orthoSize = camera.orthoSize,
            .position = ltw.matrix.GetTranslation(),
            .rotation = decomposeResult.Unwrap().rotation,
        };

        if (!bestCandidate.has_value() || candidate.priority > bestCandidate->priority ||
            (candidate.priority == bestCandidate->priority &&
             candidate.entity.index < bestCandidate->entity.index)) {
            bestCandidate = candidate;
        }
    });

    // Write default (no active camera) first.
    if (!bestCandidate.has_value()) {
        world_.SetSingleton<duct::scene::CameraView>(duct::scene::CameraView{});
        return;
    }

    const auto& best = *bestCandidate;

    // Derive forward/up from rotation.
    const auto forward = best.rotation.RotateVector(duct::math::float3{0.0F, 0.0F, -1.0F});
    const auto up = best.rotation.RotateVector(duct::math::float3{0.0F, 1.0F, 0.0F});

    // Build view matrix.
    const auto center = best.position + forward;
    auto viewResult = duct::math::float4x4::TryLookAt(best.position, center, up);
    if (viewResult.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "TryLookAt failed for camera entity %u", best.entity.index);
        world_.SetSingleton<duct::scene::CameraView>(duct::scene::CameraView{});
        return;
    }

    // Build projection matrix.
    duct::Result<duct::math::float4x4> projResult = duct::Result<duct::math::float4x4>::Err(
        duct::ErrorCode::InvalidData, "", duct::ErrorSubsystem::Application);
    if (best.projection == ProjectionType::Perspective) {
        projResult =
            duct::math::float4x4::TryPerspective(best.fovY, aspect, best.nearPlane, best.farPlane);
    } else {
        // Orthographic: compute left/right/bottom/top from orthoSize and aspect.
        const float halfHeight = best.orthoSize;
        const float halfWidth = halfHeight * aspect;
        const auto orthoMatrix = duct::math::float4x4::Ortho(
            -halfWidth, halfWidth, -halfHeight, halfHeight, best.nearPlane, best.farPlane);
        projResult = duct::Result<duct::math::float4x4>::Ok(orthoMatrix);
    }

    if (projResult.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "Projection matrix failed for camera entity %u: %s",
                      best.entity.index, std::string(projResult.GetError().Message()).c_str());
        world_.SetSingleton<duct::scene::CameraView>(duct::scene::CameraView{});
        return;
    }

    const auto viewMatrix = std::move(viewResult).Unwrap();
    const auto projectionMatrix = std::move(projResult).Unwrap();

    duct::scene::CameraView viewData;
    viewData.hasActiveCamera = true;
    viewData.viewMatrix = viewMatrix;
    viewData.projectionMatrix = projectionMatrix;
    viewData.viewProjectionMatrix = projectionMatrix * viewMatrix;
    viewData.cameraPosition = best.position;

    world_.SetSingleton<duct::scene::CameraView>(std::move(viewData));
}

} // namespace duct::camera
