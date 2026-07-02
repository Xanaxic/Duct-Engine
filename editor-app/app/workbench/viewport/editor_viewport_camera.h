#pragma once

// Editor viewport camera — app-layer seam.
//
// EditorViewportCameraState and EditorViewportCameraTuning are defined in
// engine/ui/editor_framework/editor_viewport_camera_tuning.h so that
// duct_editor_framework (navigation tool, settings IO) can use them without
// a reverse dependency on duct_editor_app.
//
// This header re-exports those types and adds BuildEditorSceneCameraView,
// which requires duct_scene and therefore lives at the app layer.

#include "engine/core/error/result.h"
#include "engine/scene/components/camera_view.h"
#include "engine/ui/editor_framework/editor_viewport_camera_tuning.h"

#include <cstdint>

namespace duct::editor {

struct EditorViewportSize {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

// The editor camera is editor runtime state, not scene data. Returning a
// SceneCameraView keeps the preview renderer on its existing render contract
// without minting a CameraComponent entity that serializer would have to skip.
[[nodiscard]] auto BuildEditorSceneCameraView(const EditorViewportCameraState& camera,
                                              std::uint32_t viewportWidth,
                                              std::uint32_t viewportHeight)
    -> Result<scene::SceneCameraView>;

} // namespace duct::editor
