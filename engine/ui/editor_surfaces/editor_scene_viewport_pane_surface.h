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

enum class SceneViewportPaneMode : std::uint8_t {
    VisualHarness,
    Product,
};

enum class SceneViewportTextureState : std::uint8_t {
    Unavailable,
    Valid,
};

struct SceneViewportTextureSlot {
    SceneViewportTextureState state = SceneViewportTextureState::Unavailable;
    ui_runtime::UiTextureHandle texture{};
    dgui::UvRect uv{};
    dgui::Color tint = 0xFFFFFFFFU;
    std::string_view unavailableReason{};
};

struct SceneViewportPaneMetrics {
    float quadCellGap = 2.0F;
};

struct SceneViewportOverlayFrame {
    dgui::Rect imageRect{};
    float dpiScale = 1.0F;
    dgui::InputState input{};
    bool imageHovered = false;
    bool imageFocused = false;
    bool interactionEnabled = true;
    // Duct activation ownership for this frame: the viewport input arbiter decided the pointer
    // belongs to the viewport and the gizmo may claim a click. The overlay must thread it through
    // to the native gizmo activation.
    bool activationAllowed = false;
};

struct SceneViewportOverlayResult {
    bool pointerHovered = false;
    bool pointerActive = false;
};

class ISceneViewportOverlay {
  public:
    virtual ~ISceneViewportOverlay() = default;
    [[nodiscard]] virtual auto Draw(dgui::Canvas& viewportCanvas,
                                    const dgui::Context& context,
                                    const SceneViewportOverlayFrame& frame)
        -> Result<SceneViewportOverlayResult> = 0;
};

struct SceneViewportPaneDesc {
    dgui::Rect contentRect{};
    SceneViewportPaneMode mode = SceneViewportPaneMode::VisualHarness;
    SceneViewportPaneMetrics metrics{};
    SceneViewportModel model{};
    SceneViewportFonts fonts{};
    SceneViewportStyle style{};
    SceneViewportTextureSlot texture{};
    ui_runtime::UiLayoutScale uiScale;
    // Screen-space pointer facts used to report pane hover. The pane reads this geometrically and
    // never registers a hit target for it, so reporting hover cannot steal input from the image.
    dgui::InputState input{};
    bool interactionEnabled = true;
    // Keyboard ownership of the viewport, decided by the product event path (ViewportController).
    // This is the single focus fact; no draw-time ImGui focus is used.
    bool viewportKeyboardOwned = false;
    const dgui::Context* context = nullptr;
    ISceneViewportOverlay* overlay = nullptr;
};

struct SceneViewportPaneGeometry {
    dgui::Rect paneRect{};
    dgui::Rect imageRect{};
    float dpiScale = 1.0F;
    bool visible = true;
    bool paneFocused = false;
    bool paneHovered = false;
    bool imageFocused = false;
    bool imageHovered = false;
};

struct SceneViewportPaneResult {
    SceneViewportPaneGeometry geometry{};
    std::vector<SceneViewportIntent> intents;
    bool chromePointerClaimed = false;
    bool scenePreviewAvailable = false;
    // Surface-local overlay claim from this frame's overlay pass.
    SceneViewportOverlayResult overlayClaim{};
};

[[nodiscard]] auto ValidateSceneViewportPane(const SceneViewportPaneDesc& desc)
    -> Result<void>;
[[nodiscard]] auto
BuildSceneViewportPaneGeometry(const SceneViewportPaneDesc& desc)
    -> Result<SceneViewportPaneGeometry>;
[[nodiscard]] auto DrawSceneViewportPane(dgui::Canvas& canvas,
                                               const SceneViewportPaneDesc& desc)
    -> Result<SceneViewportPaneResult>;

} // namespace duct::editor
