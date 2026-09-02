#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"

#include <cstdint>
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

struct EditorSceneViewportPaneMetrics {
    float quadCellGap = 2.0F;
};

struct EditorSceneViewportOverlayFrame {
    dgui::DguiRect imageRect{};
    float dpiScale = 1.0F;
    dgui::DguiInputState input{};
    bool imageHovered = false;
    bool imageActive = false;
    bool imageFocused = false;
    bool interactionEnabled = true;
};

class IEditorSceneViewportOverlay {
  public:
    virtual ~IEditorSceneViewportOverlay() = default;
    [[nodiscard]] virtual auto Draw(dgui::DguiCanvas& viewportCanvas,
                                    const dgui::DguiContext& context,
                                    const EditorSceneViewportOverlayFrame& frame)
        -> Result<void> = 0;
};

struct EditorSceneViewportPaneDesc {
    dgui::DguiRect contentRect{};
    EditorSceneViewportPaneMode mode = EditorSceneViewportPaneMode::VisualHarness;
    EditorSceneViewportPaneMetrics metrics{};
    EditorSceneViewportModel model{};
    EditorSceneViewportFonts fonts{};
    EditorSceneViewportStyle style{};
    EditorSceneViewportTextureSlot texture{};
    dgui::DguiId imageId{.value = "editor.scene_viewport.image"};
    ui_runtime::UiLayoutScale uiScale;
    // Screen-space pointer facts used to report pane hover. The pane reads this geometrically and
    // never registers a hit target for it, so reporting hover cannot steal input from the image.
    dgui::DguiInputState input{};
    bool interactionEnabled = true;
    const dgui::DguiContext* context = nullptr;
    IEditorSceneViewportOverlay* overlay = nullptr;
};

struct EditorSceneViewportPaneGeometry {
    dgui::DguiRect paneRect{};
    dgui::DguiRect imageRect{};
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
    bool chromePointerClaimed = false;
    bool scenePreviewAvailable = false;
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
