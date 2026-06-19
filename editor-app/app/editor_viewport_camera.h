#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/angle.h"
#include "engine/core/math/constants.h"
#include "engine/core/math/vec3.h"
#include "engine/scene/components/camera_view.h"

#include <cstdint>

namespace duct::editor {

struct EditorViewportSize {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct EditorViewportCameraState {
    math::float3 position{0.0F, 2.0F, -6.0F};
    float yawRadians = 0.0F;
    float pitchRadians = 0.0F;
    float verticalFovRadians = math::DegreesToRadians(60.0F);
    float nearPlane = 0.1F;
    float farPlane = 1000.0F;
};

// The editor camera is editor runtime state, not scene data. Returning a
// SceneCameraView keeps the preview renderer on its existing render contract
// without minting a CameraComponent entity that serializer would have to skip.
[[nodiscard]] auto BuildEditorSceneCameraView(const EditorViewportCameraState& camera,
                                              std::uint32_t viewportWidth,
                                              std::uint32_t viewportHeight)
    -> Result<scene::SceneCameraView>;

} // namespace duct::editor
