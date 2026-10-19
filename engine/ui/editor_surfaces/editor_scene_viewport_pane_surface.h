#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"

#include <cstdint>
#include <optional>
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
    static constexpr float kCellGap = 2.0F;
    static constexpr float kMinimumCellSize = 120.0F;
    static constexpr float kSplitterHitWidth = 4.0F;
    float cellGap = kCellGap;
    float minimumCellSize = kMinimumCellSize;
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
    std::size_t slot = 0;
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
    SplitRatios splitRatios{};
    std::optional<SplitterGesture> splitterGesture{};
    Model model{};
    Fonts fonts{};
    Style style{};
    std::array<TextureSlot, 4> textures{};
    ui_runtime::LayoutScale uiScale;
    // Screen-space pointer facts used to report pane hover. The pane reads this geometrically and
    // never registers a hit target for it, so reporting hover cannot steal input from the image.
    dgui::InputState input{};
    bool interactionEnabled = true;
    // Read-only Workbench focus projection; it does not authorize pointer activation.
    bool focused = false;
    const dgui::Context* context = nullptr;
    IOverlay* overlay = nullptr;
};

struct PaneGeometry {
    ChromeRects chromeRects{};
    std::array<dgui::Rect, 3> splitterRects{}; // X, Y, then Four's central intersection.
    dgui::Rect paneRect{};
    dgui::Rect imageRect{};
    float dpiScale = 1.0F;
    bool visible = true;
    bool paneFocused = false;
    bool paneHovered = false;
    bool imageFocused = false;
    bool imageHovered = false;

    [[nodiscard]] auto ContainsSplitter(dgui::Vec2 pointer) const noexcept -> bool;
};

struct PaneResult {
    PaneGeometry geometry{};
    std::array<PaneGeometry, 4> cells{};
    std::size_t viewCount = 0;
    std::array<bool, 4> scenePreviewAvailable{};
    std::vector<Intent> intents{};
    bool chromePointerClaimed = false;
    // Surface-local overlay claim from this frame's overlay pass.
    std::array<OverlayResult, 4> overlayClaims{};
};

[[nodiscard]] auto ValidatePane(const PaneDesc& desc) -> Result<void>;
[[nodiscard]] auto BuildPaneGeometry(const PaneDesc& desc) -> Result<PaneResult>;
[[nodiscard]] auto DrawPane(dgui::Canvas& canvas, const PaneDesc& desc) -> Result<PaneResult>;

} // namespace duct::editor::scene_viewport
