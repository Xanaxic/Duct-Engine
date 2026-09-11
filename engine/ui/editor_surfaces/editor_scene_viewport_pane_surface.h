#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"

#include <cstdint>
#include <string_view>

namespace duct::editor::scene_viewport {

enum class PaneMode : std::uint8_t {
    VisualHarness,
    Product,
};

enum class TextureState : std::uint8_t {
    Unavailable,
    Valid,
};

struct TextureSlot {
    TextureState state = TextureState::Unavailable;
    ui_runtime::UiTextureHandle texture{};
    dgui::UvRect uv{};
    dgui::Color tint = 0xFFFFFFFFU;
    std::string_view unavailableReason{};
};

struct PaneMetrics {
    float quadCellGap = 2.0F;
};

struct OverlayFrame {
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

struct OverlayResult {
    bool pointerHovered = false;
    bool pointerActive = false;
};

class IOverlay {
  public:
    virtual ~IOverlay() = default;
    [[nodiscard]] virtual auto Draw(dgui::Canvas& viewportCanvas, const dgui::Context& context,
                                    const OverlayFrame& frame) -> Result<OverlayResult> = 0;
};

struct PaneDesc {
    dgui::Rect contentRect{};
    PaneMode mode = PaneMode::VisualHarness;
    PaneMetrics metrics{};
    Model model{};
    Fonts fonts{};
    Style style{};
    TextureSlot texture{};
    ui_runtime::LayoutScale uiScale;
    // Screen-space pointer facts used to report pane hover. The pane reads this geometrically and
    // never registers a hit target for it, so reporting hover cannot steal input from the image.
    dgui::InputState input{};
    bool interactionEnabled = true;
    // Keyboard ownership of the viewport, decided by the product event path (ViewportController).
    // This is the single focus fact; no draw-time ImGui focus is used.
    bool viewportKeyboardOwned = false;
    const dgui::Context* context = nullptr;
    IOverlay* overlay = nullptr;
};

struct PaneGeometry {
    dgui::Rect paneRect{};
    dgui::Rect imageRect{};
    float dpiScale = 1.0F;
    bool visible = true;
    bool paneFocused = false;
    bool paneHovered = false;
    bool imageFocused = false;
    bool imageHovered = false;
};

struct PaneResult {
    PaneGeometry geometry{};
    std::vector<Intent> intents;
    bool chromePointerClaimed = false;
    bool scenePreviewAvailable = false;
    // Surface-local overlay claim from this frame's overlay pass.
    OverlayResult overlayClaim{};
};

[[nodiscard]] auto ValidatePane(const PaneDesc& desc) -> Result<void>;
[[nodiscard]] auto BuildPaneGeometry(const PaneDesc& desc) -> Result<PaneGeometry>;
[[nodiscard]] auto DrawPane(dgui::Canvas& canvas, const PaneDesc& desc) -> Result<PaneResult>;

} // namespace duct::editor::scene_viewport
