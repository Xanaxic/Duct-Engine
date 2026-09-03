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
    bool imageFocused = false;
    bool interactionEnabled = true;
    // Duct activation ownership for this frame: the viewport input arbiter decided the pointer
    // belongs to the viewport and the gizmo may claim a click. The overlay must thread it through
    // to the native gizmo activation.
    bool activationAllowed = false;
};

struct EditorSceneViewportOverlayResult {
    bool pointerHovered = false;
    bool pointerActive = false;
};

class IEditorSceneViewportOverlay {
  public:
    virtual ~IEditorSceneViewportOverlay() = default;
    [[nodiscard]] virtual auto Draw(dgui::DguiCanvas& viewportCanvas,
                                    const dgui::DguiContext& context,
                                    const EditorSceneViewportOverlayFrame& frame)
        -> Result<EditorSceneViewportOverlayResult> = 0;
};

struct EditorSceneViewportPaneDesc {
    dgui::DguiRect contentRect{};
    EditorSceneViewportPaneMode mode = EditorSceneViewportPaneMode::VisualHarness;
    EditorSceneViewportPaneMetrics metrics{};
    EditorSceneViewportModel model{};
    EditorSceneViewportFonts fonts{};
    EditorSceneViewportStyle style{};
    EditorSceneViewportTextureSlot texture{};
    ui_runtime::UiLayoutScale uiScale;
    // Screen-space pointer facts used to report pane hover. The pane reads this geometrically and
    // never registers a hit target for it, so reporting hover cannot steal input from the image.
    dgui::DguiInputState input{};
    bool interactionEnabled = true;
    // Keyboard ownership of the viewport, decided by the product event path (EditorViewportController).
    // This is the single focus fact; no draw-time ImGui focus is used.
    bool viewportKeyboardOwned = false;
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
};

struct EditorSceneViewportPaneResult {
    EditorSceneViewportPaneGeometry geometry{};
    std::vector<EditorSceneViewportIntent> intents;
    bool chromePointerClaimed = false;
    bool scenePreviewAvailable = false;
    // Surface-local overlay claim from this frame's overlay pass.
    EditorSceneViewportOverlayResult overlayClaim{};
};

[[nodiscard]] auto ValidateEditorSceneViewportPane(const EditorSceneViewportPaneDesc& desc)
    -> Result<void>;
[[nodiscard]] auto
BuildEditorSceneViewportPaneGeometry(const EditorSceneViewportPaneDesc& desc)
    -> Result<EditorSceneViewportPaneGeometry>;
[[nodiscard]] auto DrawEditorSceneViewportPane(dgui::DguiCanvas& canvas,
                                               const EditorSceneViewportPaneDesc& desc)
    -> Result<EditorSceneViewportPaneResult>;

} // namespace duct::editor
