#include "editor_viewport_camera.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/quat.h"

#include <string>

namespace duct::editor {

namespace {

[[nodiscard]] auto ValidateCameraState(const EditorViewportCameraState& camera) -> Result<void> {
    if (!duct::math::IsFinite(camera.position) || !duct::math::IsFinite(camera.yawRadians) ||
        !duct::math::IsFinite(camera.pitchRadians) ||
        !duct::math::IsFinite(camera.verticalFovRadians) ||
        !duct::math::IsFinite(camera.nearPlane) || !duct::math::IsFinite(camera.farPlane)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor viewport camera contains non-finite values");
    }
    return Result<void>::Ok();
}

} // namespace

auto BuildEditorSceneCameraView(const EditorViewportCameraState& camera,
                                std::uint32_t viewportWidth, std::uint32_t viewportHeight)
    -> Result<scene::SceneCameraView> {
    if (viewportWidth == 0 || viewportHeight == 0) {
        return Result<scene::SceneCameraView>::Err(
            ErrorCode::InvalidData, "Editor viewport camera requires non-zero viewport size");
    }
    if (auto validate = ValidateCameraState(camera); validate.IsErr()) {
        return Result<scene::SceneCameraView>::Err(validate.GetError(),
                                                   std::string(validate.GetMessage()));
    }

    const auto rotation = duct::math::Quat::FromEuler(camera.pitchRadians, camera.yawRadians, 0.0F);
    const auto forward = rotation.RotateVector(duct::math::float3{0.0F, 0.0F, -1.0F});
    const auto up = rotation.RotateVector(duct::math::float3{0.0F, 1.0F, 0.0F});

    auto viewResult =
        duct::math::float4x4::TryLookAt(camera.position, camera.position + forward, up);
    if (viewResult.IsErr()) {
        return Result<scene::SceneCameraView>::Err(viewResult.GetError(),
                                                   std::string(viewResult.GetMessage()));
    }

    const float aspectRatio =
        static_cast<float>(viewportWidth) / static_cast<float>(viewportHeight);
    auto projectionResult = duct::math::float4x4::TryPerspective(
        camera.verticalFovRadians, aspectRatio, camera.nearPlane, camera.farPlane);
    if (projectionResult.IsErr()) {
        return Result<scene::SceneCameraView>::Err(projectionResult.GetError(),
                                                   std::string(projectionResult.GetMessage()));
    }

    const auto viewMatrix = viewResult.Unwrap();
    const auto projectionMatrix = projectionResult.Unwrap();

    scene::SceneCameraView view;
    view.hasActiveCamera = true;
    view.viewMatrix = viewMatrix;
    view.projectionMatrix = projectionMatrix;
    view.viewProjectionMatrix = projectionMatrix * viewMatrix;
    view.cameraPosition = camera.position;
    return Result<scene::SceneCameraView>::Ok(view);
}

} // namespace duct::editor
