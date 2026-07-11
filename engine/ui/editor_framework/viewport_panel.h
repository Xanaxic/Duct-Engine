#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"
#include "engine/ui/editor_widgets/editor_viewport_rect.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"

#include <cstdint>

namespace duct::editor_framework {

/// State + draw logic for the editor viewport surface. Native UI access stays
/// inside DGUI; the panel only owns viewport geometry and the product texture
/// contract.
class ViewportPanel final : public IEditorPanel {
  public:
    /// Legacy overload retained as an explicit migration guard. Hosts must use
    /// the EditorPanelContext path so the product stays on the DGUI frame.
    auto Draw(ui_runtime::UiTextureHandle viewportTexture) -> Result<void>;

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
