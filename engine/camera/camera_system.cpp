#include "camera_system.h"
#include "camera_component.h"
#include "engine/core/log/log.h"
#include "engine/core/math/constants.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/quat.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/camera_view.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/viewport.h"

#include <cmath>
#include <optional>
#include <string>
#include <tuple>
#include <utility>

namespace duct::camera {

static constexpr log::Category kLogCategory{"CameraSystem"};

namespace {

auto CameraIdentityPrecedes(const ecs::World& world, ecs::EntityHandle candidate,
                            ecs::EntityHandle current) -> bool {
    const auto* candidateId = world.TryGetComponent<scene::SceneId>(candidate);
    const auto* currentId = world.TryGetComponent<scene::SceneId>(current);
    const bool candidatePersistent = candidateId && !candidateId->value.IsNull();
    const bool currentPersistent = currentId && !currentId->value.IsNull();
    if (candidatePersistent != currentPersistent)
        return candidatePersistent;
    if (candidatePersistent)
        return std::tie(candidateId->value.hi, candidateId->value.lo) <
               std::tie(currentId->value.hi, currentId->value.lo);
    return candidate.index < current.index;
}

} // namespace

CameraSystem::CameraSystem(duct::ecs::World& world) : duct::ecs::System(world) {}

auto CameraSystem::DeclareAccess() const -> duct::ecs::SystemAccess {
    // Reads active cameras and their world transform plus the viewport aspect
    // (a resource singleton); writes the resolved camera view as a resource.
    return duct::ecs::SystemAccess{}
        .Reads<CameraComponent>()
        .Reads<duct::scene::LocalToWorld>()
        .Reads<duct::scene::SceneId>()
        .ReadsResource<duct::scene::Viewport>()
        .WritesResource<duct::scene::CameraView>();
}

auto FindActiveCamera(const ecs::World& world, InvalidCameraReporter reportInvalid)
    -> std::optional<ecs::EntityHandle> {
    std::optional<ecs::EntityHandle> best;
    std::int32_t bestPriority = 0;
    world.ForEachEntityWith<CameraComponent, duct::scene::LocalToWorld>(
        [&](duct::ecs::EntityHandle entity, const CameraComponent& camera,
            const duct::scene::LocalToWorld& ltw) {
            if (!camera.active)
                return;
            const auto invalid = [&](InvalidCameraReason reason) {
                if (reportInvalid)
                    reportInvalid(entity, camera, reason);
            };
            if (camera.projection == ProjectionType::Perspective) {
                const bool fovInvalid = !std::isfinite(camera.fovY) || camera.fovY <= 0.0F ||
                                        camera.fovY >= duct::math::kPi;
                if (fovInvalid) {
                    invalid(InvalidCameraReason::FieldOfView);
                    return;
                }
                if (!std::isfinite(camera.nearPlane) || camera.nearPlane <= duct::math::kEpsilon) {
                    invalid(InvalidCameraReason::NearPlane);
                    return;
                }
                if (!std::isfinite(camera.farPlane) || camera.farPlane <= camera.nearPlane) {
                    invalid(InvalidCameraReason::FarPlane);
                    return;
                }
            } else {
                // Orthographic: validate near/far.
                if (!std::isfinite(camera.nearPlane) || !std::isfinite(camera.farPlane) ||
                    camera.farPlane <= camera.nearPlane) {
                    invalid(InvalidCameraReason::OrthographicDepthRange);
                    return;
                }
                if (!std::isfinite(camera.orthoSize) || camera.orthoSize <= 0.0F) {
                    invalid(InvalidCameraReason::OrthographicSize);
                    return;
                }
            }

            auto decomposeResult = ltw.matrix.TryDecompose();
            if (decomposeResult.IsErr()) {
                invalid(InvalidCameraReason::WorldTransform);
                return;
            }

            if (!best || camera.priority > bestPriority ||
                (camera.priority == bestPriority && CameraIdentityPrecedes(world, entity, *best))) {
                best = entity;
                bestPriority = camera.priority;
            }
        });
    return best;
}

void CameraSystem::OnUpdate() {
    float aspect = 16.0F / 9.0F;
    auto vpResult = world_.GetSingleton<duct::scene::Viewport>();
    if (vpResult.IsOk())
        aspect = vpResult.Unwrap().get().aspectRatio;
    if (!std::isfinite(aspect) || aspect <= 0.0F) {
        DUCT_LOG_WARN(kLogCategory, "Invalid SceneViewport aspect ratio %.2f",
                      static_cast<double>(aspect));
        world_.SetSingleton<duct::scene::CameraView>(duct::scene::CameraView{});
        return;
    }

    const auto active =
        FindActiveCamera(world_, [](ecs::EntityHandle entity, const CameraComponent& camera,
                                    InvalidCameraReason reason) {
            switch (reason) {
            case InvalidCameraReason::FieldOfView:
                DUCT_LOG_WARN(kLogCategory, "Camera entity %u: invalid FOV %.2f, skipping",
                              entity.index, static_cast<double>(camera.fovY));
                break;
            case InvalidCameraReason::NearPlane:
                DUCT_LOG_WARN(kLogCategory, "Camera entity %u: invalid nearPlane %.6g, skipping",
                              entity.index, static_cast<double>(camera.nearPlane));
                break;
            case InvalidCameraReason::FarPlane:
                DUCT_LOG_WARN(kLogCategory,
                              "Camera entity %u: invalid farPlane %.2f (near=%.6g), skipping",
                              entity.index, static_cast<double>(camera.farPlane),
                              static_cast<double>(camera.nearPlane));
                break;
            case InvalidCameraReason::OrthographicDepthRange:
                DUCT_LOG_WARN(
                    kLogCategory,
                    "Camera entity %u: invalid near/far for ortho (near=%.6g, far=%.2f), skipping",
                    entity.index, static_cast<double>(camera.nearPlane),
                    static_cast<double>(camera.farPlane));
                break;
            case InvalidCameraReason::OrthographicSize:
                DUCT_LOG_WARN(kLogCategory, "Camera entity %u: invalid orthoSize %.2f, skipping",
                              entity.index, static_cast<double>(camera.orthoSize));
                break;
            case InvalidCameraReason::WorldTransform:
                DUCT_LOG_WARN(kLogCategory,
                              "Camera entity %u: world transform cannot be decomposed, skipping",
                              entity.index);
                break;
            }
        });

    if (!active) {
        world_.SetSingleton<duct::scene::CameraView>(duct::scene::CameraView{});
        return;
    }
    const auto cameraResult = world_.GetComponent<CameraComponent>(*active);
    const auto& best = cameraResult.Unwrap().get();
    const auto& matrix = world_.GetComponent<scene::LocalToWorld>(*active).Unwrap().get().matrix;
    const auto position = matrix.GetTranslation();
    const auto rotation = matrix.TryDecompose().Unwrap().rotation;

    // Derive forward/up from rotation.
    const auto forward = rotation.RotateVector(duct::math::float3{0.0F, 0.0F, -1.0F});
    const auto up = rotation.RotateVector(duct::math::float3{0.0F, 1.0F, 0.0F});

    // Build view matrix.
    const auto center = position + forward;
    auto viewResult = duct::math::float4x4::TryLookAt(position, center, up);
    if (viewResult.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "TryLookAt failed for camera entity %u", active->index);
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
                      active->index, std::string(projResult.GetError().Message()).c_str());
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
    viewData.cameraPosition = position;
    viewData.cameraEntity = *active;

    world_.SetSingleton<duct::scene::CameraView>(std::move(viewData));
}

} // namespace duct::camera
