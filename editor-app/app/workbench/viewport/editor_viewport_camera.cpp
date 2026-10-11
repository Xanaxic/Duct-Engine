#include "editor_viewport_camera.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/math/mat4.h"

#include <string>

namespace duct::editor {

auto ValidateViewportCameraState(const ViewportCameraState& camera) -> Result<void> {
    if (!duct::math::IsFinite(camera.position) || !duct::math::IsFinite(camera.yawRadians) ||
        !duct::math::IsFinite(camera.pitchRadians) ||
        !duct::math::IsFinite(camera.horizontalFovRadians) ||
        !duct::math::IsFinite(camera.nearPlane) || !duct::math::IsFinite(camera.farPlane) ||
        !IsValidViewportProjection(camera.projection) ||
        !duct::math::IsFinite(camera.orthographicHeight) || camera.orthographicHeight <= 0.0F ||
        !duct::math::IsFinite(camera.focusDistance) || camera.nearPlane <= 0.0F ||
        camera.farPlane <= camera.nearPlane || camera.horizontalFovRadians <= 0.0F ||
        camera.horizontalFovRadians >= math::kPi) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor viewport camera requires finite values and a valid "
                                 "Perspective or orthographic projection",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto BuildSceneCameraView(const ViewportCameraState& camera, std::uint32_t viewportWidth,
                          std::uint32_t viewportHeight) -> Result<scene::CameraView> {
    if (viewportWidth == 0 || viewportHeight == 0) {
        return Result<scene::CameraView>::Err(
            ErrorCode::InvalidData, "Editor viewport camera requires non-zero viewport size",
            duct::ErrorSubsystem::Editor);
    }
    if (auto validate = ValidateViewportCameraState(camera); validate.IsErr()) {
        return Result<scene::CameraView>::Err(std::move(validate).TakeError());
    }

    const auto axes = BuildViewportCameraAxes(camera);

    auto viewResult =
        duct::math::float4x4::TryLookAt(camera.position, camera.position + axes.forward, axes.up);
    if (viewResult.IsErr()) {
        return Result<scene::CameraView>::Err(std::move(viewResult).TakeError());
    }

    const float aspectRatio =
        static_cast<float>(viewportWidth) / static_cast<float>(viewportHeight);
    const float verticalFovRadians =
        VerticalFovFromHorizontal(camera.horizontalFovRadians, aspectRatio);
    auto projectionResult =
        camera.projection == ViewportProjection::Perspective
            ? duct::math::float4x4::TryPerspective(verticalFovRadians, aspectRatio,
                                                   camera.nearPlane, camera.farPlane)
            : Result<math::float4x4>::Ok(math::float4x4::Ortho(
                  -camera.orthographicHeight * aspectRatio * 0.5F,
                  camera.orthographicHeight * aspectRatio * 0.5F, -camera.orthographicHeight * 0.5F,
                  camera.orthographicHeight * 0.5F, -camera.farPlane, camera.farPlane));
    if (projectionResult.IsErr()) {
        return Result<scene::CameraView>::Err(std::move(projectionResult).TakeError());
    }

    const auto viewMatrix = viewResult.Unwrap();
    const auto projectionMatrix = projectionResult.Unwrap();

    scene::CameraView view;
    view.hasActiveCamera = true;
    view.viewMatrix = viewMatrix;
    view.projectionMatrix = projectionMatrix;
    view.viewProjectionMatrix = projectionMatrix * viewMatrix;
    view.cameraPosition = camera.position;
    return Result<scene::CameraView>::Ok(view);
}

} // namespace duct::editor
