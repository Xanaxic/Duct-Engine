#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/imgui_backend/imgui_texture_registry.h"

#include <cstdint>

namespace duct::editor_framework {

/// State + draw logic for the editor "Viewport" panel: an ImGui window that
/// displays a registered offscreen color texture (the tonemapped ViewportColor)
/// via ImGui::Image and reports its content-region size back so the render path
/// can drive the offscreen resolution from the panel.
///
/// The panel does NOT own the texture or talk to the ImGui backend directly: it
/// receives an already-registered UiTextureId and only renders + records state.
/// This keeps it a pure L10 framework piece with no application dependency.
class ViewportPanel {
  public:
    /// Draw the "Viewport" window with the given registered texture. The texture
    /// id must be valid (resolved/registered by the caller via the ImGui
    /// backend). Records content size, screen rect and mouse-inside state for
    /// the current frame. Returns Err only on a contract violation (invalid id).
    auto Draw(imgui_backend::UiTextureId viewportTexture) -> Result<void>;

    /// Content-region width in pixels recorded by the last Draw(). Zero until the
    /// panel has been drawn at least once with a non-collapsed window.
    [[nodiscard]] auto ContentWidth() const noexcept -> std::uint32_t { return contentWidth_; }
    [[nodiscard]] auto ContentHeight() const noexcept -> std::uint32_t { return contentHeight_; }

    /// True when the mouse hovered the viewport image area during the last Draw().
    /// Used by input routing (E5) to decide whether a pointer event targets the
    /// viewport. v0 records it but does not yet drive a camera/picking route.
    [[nodiscard]] auto MouseInside() const noexcept -> bool { return mouseInside_; }

  private:
    std::uint32_t contentWidth_ = 0;
    std::uint32_t contentHeight_ = 0;
    bool mouseInside_ = false;
};

} // namespace duct::editor_framework
