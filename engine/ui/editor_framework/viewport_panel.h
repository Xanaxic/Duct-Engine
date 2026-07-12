#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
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
    [[nodiscard]] auto Desc() const noexcept -> const EditorPanelDesc& override;
    auto Draw(EditorPanelContext& ctx) -> Result<void> override;

    /// Content-region width in pixels recorded by the last Draw(). Zero until the
    /// panel has been drawn at least once with a non-collapsed window.
    [[nodiscard]] auto ContentWidth() const noexcept -> std::uint32_t { return contentWidth_; }
    [[nodiscard]] auto ContentHeight() const noexcept -> std::uint32_t { return contentHeight_; }
    [[nodiscard]] auto ViewportRect() const noexcept -> editor_widgets::EditorViewportRect {
        return contentRect_;
    }

    [[nodiscard]] auto ViewportImageInteraction() const noexcept
        -> const dgui::DguiViewportImageResult& {
        return imageInteraction_;
    }

  private:
    std::uint32_t contentWidth_ = 0;
    std::uint32_t contentHeight_ = 0;
    editor_widgets::EditorViewportRect contentRect_{};
    dgui::DguiViewportImageResult imageInteraction_{};
};

} // namespace duct::editor_framework
