#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"
#include "engine/ui/editor_framework/editor_texture_id.h"
#include "engine/ui/editor_widgets/editor_viewport_rect.h"

#include <cstdint>
#include <functional>

namespace duct::editor_framework {

/// State + draw logic for the editor "Viewport" panel: an ImGui window that
/// displays a registered offscreen color texture (the tonemapped ViewportColor)
/// via ImGui::Image and reports its content-region size back so the render path
/// can drive the offscreen resolution from the panel.
///
/// The panel receives an opaque EditorTextureId that was converted from the
/// backend-owned UiTextureId at the editor_app / imgui_backend boundary.
/// This keeps framework free of imgui_backend header and target dependencies
/// (framework may still PRIVATE-depend on imgui for immediate-mode drawing).
class ViewportPanel final : public IEditorPanel {
  public:
    /// Optional in-window overlay drawn after the viewport image, inside the
    /// "Viewport" window scope. Hosts use it for camera controls (e.g. the FOV
    /// slider) so those widgets live inside the panel without the framework
    /// panel needing to know about camera types. Invoked only when the window is
    /// visible and the image was drawn (content extent > 0).
    using OverlayDrawFn = std::function<void()>;

    /// Draw the "Viewport" window with the given registered texture. The texture
    /// id must be valid (converted by the caller from a backend UiTextureId).
    /// Records content size, screen rect and mouse-inside state for the current
    /// frame. Returns Err only on a contract violation (invalid id).
    ///
    /// @param overlay Optional callback drawn inside the Viewport window after the
    ///               image. Pass an empty std::function to draw image-only.
    auto Draw(EditorTextureId viewportTexture, const OverlayDrawFn& overlay = {}) -> Result<void>;

    [[nodiscard]] auto Desc() const noexcept -> const EditorPanelDesc& override;
    auto Draw(EditorPanelContext& ctx) -> Result<void> override;

    /// Content-region width in pixels recorded by the last Draw(). Zero until the
    /// panel has been drawn at least once with a non-collapsed window.
    [[nodiscard]] auto ContentWidth() const noexcept -> std::uint32_t { return contentWidth_; }
    [[nodiscard]] auto ContentHeight() const noexcept -> std::uint32_t { return contentHeight_; }
    [[nodiscard]] auto ViewportRect() const noexcept -> editor_widgets::EditorViewportRect {
        return contentRect_;
    }

    /// True when the mouse hovered the viewport image area during the last Draw().
    /// Used by input routing (E5) to decide whether a pointer event targets the
    /// viewport. v0 records it but does not yet drive a camera/picking route.
    [[nodiscard]] auto MouseInside() const noexcept -> bool { return mouseInside_; }

  private:
    std::uint32_t contentWidth_ = 0;
    std::uint32_t contentHeight_ = 0;
    editor_widgets::EditorViewportRect contentRect_{};
    bool mouseInside_ = false;
};

} // namespace duct::editor_framework
