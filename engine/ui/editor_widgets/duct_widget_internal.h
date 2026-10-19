#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_widgets.h"

#include <cstddef>

namespace duct::editor_widgets::detail {

struct ViewportPopupStyle {
    ui_theme::FontBinding font{};
    dgui::Color shell = 0;
    dgui::Color border = 0;
    dgui::Color text = 0;
    dgui::Color hover = 0;
    dgui::Color active = 0;
    dgui::Color transparent = 0;
    float shellPad = 0.0F;
    float rowHeight = 0.0F;
    float textInset = 0.0F;
    float endInset = 0.0F;
    float rounding = 0.0F;
    float rowRounding = 0.0F;
    float borderWidth = 0.0F;
    float minWidth = 0.0F;
    float anchorGap = 0.0F;
};

[[nodiscard]] auto ResolveViewportPopupStyle(const dgui::Context& context)
    -> Result<ViewportPopupStyle>;
[[nodiscard]] auto DrawViewportPopupShell(dgui::Canvas& canvas, const dgui::Rect& rect,
                                          const ViewportPopupStyle& style) -> Result<void>;

struct StripInsertion {
    std::size_t index = 0;
    float lineX = 0.0F;
};

// Resolves the insertion slot for a horizontal strip of laid-out tabs; each tab must expose
// `sourceIndex` (original tab index) and `rect` in strip coordinates.
template <typename Tabs>
[[nodiscard]] auto ResolveStripInsertion(const Tabs& tabs, float pointerX) -> StripInsertion {
    if (tabs.empty()) {
        return {};
    }
    StripInsertion insertion{.index = 0U, .lineX = tabs.front().rect.min.x};
    for (const auto& tab : tabs) {
        const float midpoint = (tab.rect.min.x + tab.rect.max.x) * 0.5F;
        if (pointerX < midpoint) {
            insertion.index = tab.sourceIndex;
            insertion.lineX = tab.rect.min.x;
            return insertion;
        }
        insertion.index = tab.sourceIndex + 1U;
        insertion.lineX = tab.rect.max.x;
    }
    return insertion;
}

[[nodiscard]] auto InsertionLineRect(float lineX, float thickness, const dgui::Rect& stripRect,
                                     float scale) noexcept -> dgui::Rect;

[[nodiscard]] auto ValidateStableLabel(const char* label, const char* owner) -> Result<void>;
[[nodiscard]] auto ValidateNonNegativeSize(float width, const char* owner) -> Result<void>;
[[nodiscard]] auto ValidateContext(const dgui::Context& context, const char* owner) -> Result<void>;
[[nodiscard]] auto ValidateIconRole(const dgui::Context& context, ui_theme::EditorIconRole role,
                                    const char* owner) -> Result<void>;
[[nodiscard]] auto DrawProjectManagerSelectableChrome(const dgui::Context& context,
                                                      dgui::Canvas& canvas, const dgui::Rect& rect,
                                                      const dgui::InteractionResult& interaction,
                                                      bool selected, float scale) -> Result<void>;
} // namespace duct::editor_widgets::detail
