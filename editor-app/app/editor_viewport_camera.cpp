#include "editor_viewport_camera.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/quat.h"

#include <string>

namespace duct::editor {

namespace {

[[nodiscard]] auto ValidateCameraState(const EditorViewportCameraState& camera) -> Result<void> {
    if (!math::IsFinite(camera.position) || !math::IsFinite(camera.yawRadians) ||
        !math::IsFinite(camera.pitchRadians) || !math::IsFinite(camera.verticalFovRadians) ||
        !math::IsFinite(camera.nearPlane) || !math::IsFinite(camera.farPlane)) {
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

    const auto rotation = math::Quat::FromEuler(camera.pitchRadians, camera.yawRadians, 0.0F);
    const auto forward = rotation.RotateVector(math::float3{0.0F, 0.0F, -1.0F});
    const auto up = rotation.RotateVector(math::float3{0.0F, 1.0F, 0.0F});

    auto viewResult = math::float4x4::TryLookAt(camera.position, camera.position + forward, up);
    if (viewResult.IsErr()) {
        return Result<scene::SceneCameraView>::Err(viewResult.GetError(),
                                                   std::string(viewResult.GetMessage()));
    }

    const float aspectRatio =
        static_cast<float>(viewportWidth) / static_cast<float>(viewportHeight);
    auto projectionResult = math::float4x4::TryPerspective(camera.verticalFovRadians, aspectRatio,
                                                           camera.nearPlane, camera.farPlane);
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
