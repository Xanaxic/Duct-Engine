#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"

#include <optional>

namespace duct::editor {

struct EditorSceneViewportTextureSlot {
    ui_runtime::UiTextureHandle texture{};
    dgui::DguiUvRect uv{};
    dgui::DguiColor tint = 0xFFFFFFFFU;
};

struct EditorSceneViewportPaneMetrics {
    float quadCellGap = 2.0F;
};

struct EditorSceneViewportPaneDesc {
    dgui::DguiRect contentRect{};
    EditorSceneViewportPaneMetrics metrics{};
    EditorSceneViewportModel model{};
    EditorSceneViewportFonts fonts{};
    EditorSceneViewportStyle style{};
    std::optional<EditorSceneViewportTextureSlot> texture{};
    float uiScale = 1.0F;
    bool interactionEnabled = true;
};

struct EditorSceneViewportPaneGeometry {
    dgui::DguiRect paneRect{};
    dgui::DguiRect imageRect{};
};

struct EditorSceneViewportPaneResult {
    EditorSceneViewportPaneGeometry geometry{};
    std::vector<EditorSceneViewportIntent> intents;
};

[[nodiscard]] auto ValidateEditorSceneViewportPane(const EditorSceneViewportPaneDesc& desc)
    -> Result<void>;
[[nodiscard]] auto DrawEditorSceneViewportPane(dgui::DguiCanvas& canvas,
                                               const EditorSceneViewportPaneDesc& desc)
    -> Result<EditorSceneViewportPaneResult>;

} // namespace duct::editor
