#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_dock_pane.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace duct::editor {

enum class EditorSceneViewportPaneMode : std::uint8_t {
    VisualHarness,
    Product,
};

enum class EditorSceneViewportTextureState : std::uint8_t {
    Unavailable,
    Valid,
};

struct EditorSceneViewportTextureSlot {
    EditorSceneViewportTextureState state = EditorSceneViewportTextureState::Unavailable;
    ui_runtime::UiTextureHandle texture{};
    dgui::DguiUvRect uv{};
    dgui::DguiColor tint = 0xFFFFFFFFU;
    std::string_view unavailableReason{};
};

struct EditorSceneViewportPaneHostContext {
    dgui::DguiDockHostId dockHost;
    dgui::DguiDockPaneId dockPane;
    dgui::DguiPlatformViewportId platformViewport;
    float dpiScale = 1.0F;
    bool visible = true;
    bool focused = false;
    bool hovered = false;
};

struct EditorSceneViewportPaneMetrics {
    float quadCellGap = 2.0F;
};

struct EditorSceneViewportPaneDesc {
    dgui::DguiRect contentRect{};
    EditorSceneViewportPaneMode mode = EditorSceneViewportPaneMode::VisualHarness;
    std::optional<EditorSceneViewportPaneHostContext> host{};
    EditorSceneViewportPaneMetrics metrics{};
    EditorSceneViewportModel model{};
    EditorSceneViewportFonts fonts{};
    EditorSceneViewportStyle style{};
    EditorSceneViewportTextureSlot texture{};
    dgui::DguiId imageId{.value = "editor.scene_viewport.image"};
    float uiScale = 1.0F;
    bool interactionEnabled = true;
};

struct EditorSceneViewportPaneGeometry {
    dgui::DguiRect paneRect{};
    dgui::DguiRect imageRect{};
    dgui::DguiDockHostId dockHost;
    dgui::DguiDockPaneId dockPane;
    dgui::DguiPlatformViewportId platformViewport;
    float dpiScale = 1.0F;
    bool visible = true;
    bool paneFocused = false;
    bool paneHovered = false;
    bool imageFocused = false;
    bool imageHovered = false;
    bool imageActive = false;
};

struct EditorSceneViewportPaneResult {
    EditorSceneViewportPaneGeometry geometry{};
    std::vector<EditorSceneViewportIntent> intents;
};

[[nodiscard]] auto ValidateEditorSceneViewportPane(const EditorSceneViewportPaneDesc& desc)
    -> Result<void>;
[[nodiscard]] auto
BuildEditorSceneViewportPaneGeometry(const EditorSceneViewportPaneDesc& desc,
                                     const dgui::DguiViewportImageResult& imageInteraction = {})
    -> Result<EditorSceneViewportPaneGeometry>;
[[nodiscard]] auto DrawEditorSceneViewportPane(dgui::DguiCanvas& canvas,
                                               const EditorSceneViewportPaneDesc& desc)
    -> Result<EditorSceneViewportPaneResult>;

} // namespace duct::editor
