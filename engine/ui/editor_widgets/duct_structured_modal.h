#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <optional>
#include <string_view>

namespace duct::editor_widgets {

struct DuctStructuredModalDesc {
    dgui::DguiId id{};
    std::string_view title{};
    ui_theme::UiFontRole titleFontRole = ui_theme::UiFontRole::Heading;
    dgui::DguiRect modalRect{};
    dgui::DguiRect headerRect{};
    dgui::DguiRect bodyRect{};
    dgui::DguiRect footerRect{};
    std::optional<dgui::DguiRect> sidebarRect{};
    std::optional<dgui::DguiRect> sidebarInsetRect{};
    float headerDividerOffsetY = 0.0F;
};

struct DuctStructuredModalGeometry {
    dgui::DguiRect titleRect{};
    dgui::DguiRect closeButtonRect{};
};

struct DuctStructuredModalRegions {
    dgui::DguiRect headerRect{};
    dgui::DguiRect bodyRect{};
    dgui::DguiRect footerRect{};
};

struct DuctStructuredModalResult {
    DuctStructuredModalGeometry geometry{};
    bool closeClicked = false;
};

/// Tiles header, body, and footer inside `modalRect`. Header must be tall enough for the catalog
/// close action; body must remain a finite non-empty band.
[[nodiscard]] auto ResolveDuctStructuredModalRegions(dgui::DguiRect modalRect, float headerHeight,
                                                     float footerHeight)
    -> Result<DuctStructuredModalRegions>;

/// Resolves the catalog modal header geometry without drawing. The body, footer, and optional
/// sidebar regions must form one contained structured modal surface.
[[nodiscard]] auto ResolveDuctStructuredModalGeometry(const DuctStructuredModalDesc& desc)
    -> Result<DuctStructuredModalGeometry>;

/// Draws the catalog structured modal shell. Product code retains popup lifecycle, Escape/Enter
/// policy, form state, and close transaction ownership.
[[nodiscard]] auto DuctStructuredModal(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                       const DuctStructuredModalDesc& desc)
    -> Result<DuctStructuredModalResult>;

} // namespace duct::editor_widgets
