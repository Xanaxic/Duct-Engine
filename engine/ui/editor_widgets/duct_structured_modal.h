#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <optional>
#include <string_view>

namespace duct::editor_widgets {

struct StructuredModalDesc {
    dgui::Id id{};
    std::string_view title{};
    ui_theme::UiFontRole titleFontRole = ui_theme::UiFontRole::Heading;
    dgui::Rect modalRect{};
    dgui::Rect headerRect{};
    dgui::Rect bodyRect{};
    dgui::Rect footerRect{};
    std::optional<dgui::Rect> sidebarRect{};
    std::optional<dgui::Rect> sidebarInsetRect{};
    float headerDividerOffsetY = 0.0F;
};

struct StructuredModalGeometry {
    dgui::Rect titleRect{};
    dgui::Rect closeButtonRect{};
};

struct StructuredModalRegions {
    dgui::Rect headerRect{};
    dgui::Rect bodyRect{};
    dgui::Rect footerRect{};
};

struct StructuredModalResult {
    StructuredModalGeometry geometry{};
    bool closeClicked = false;
};

/// Tiles header, body, and footer inside `modalRect`. Header must be tall enough for the catalog
/// close action; body must remain a finite non-empty band.
[[nodiscard]] auto ResolveStructuredModalRegions(dgui::Rect modalRect, float headerHeight,
                                                     float footerHeight)
    -> Result<StructuredModalRegions>;

/// Resolves the catalog modal header geometry without drawing. The body, footer, and optional
/// sidebar regions must form one contained structured modal surface.
[[nodiscard]] auto ResolveStructuredModalGeometry(const StructuredModalDesc& desc)
    -> Result<StructuredModalGeometry>;

/// Draws the catalog structured modal shell. Product code retains popup lifecycle, Escape/Enter
/// policy, form state, and close transaction ownership.
[[nodiscard]] auto StructuredModal(const dgui::Context& context, dgui::Canvas& canvas,
                                       const StructuredModalDesc& desc)
    -> Result<StructuredModalResult>;

} // namespace duct::editor_widgets
