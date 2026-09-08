#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_id.h"
#include <cstdint>
#include <string_view>

namespace duct::editor_widgets {

enum class PanelHeaderKind : std::uint8_t {
    Inspector,
    Workspace,
};

struct PanelHeaderDesc {
    dgui::Id id{};
    dgui::Rect rect{};
    PanelHeaderKind kind = PanelHeaderKind::Inspector;
    std::string_view title{};
    ui_runtime::UiLayoutScale scale;
};

struct PanelHeaderResult {};

struct HeaderDropShadowDesc {
    dgui::Rect headerRect{};
    ui_runtime::UiLayoutScale scale;
};

/// Draws the shared downward-fading edge shadow used below top chrome. This is a visual recipe
/// shared by separate Header, Tab, and Toolbar families; it does not make those controls one
/// family.
[[nodiscard]] auto DrawHeaderDropShadow(const dgui::Context& context,
                                            dgui::Canvas& canvas,
                                            const HeaderDropShadowDesc& desc) -> Result<void>;

/// Draws one ordinary panel header. Catalog PanelHeader is pending, so regional pixels stay as
/// they are: Inspector keeps title + more glyph; Workspace keeps chrome and optional title.
/// Hierarchy tabs, Console/Asset toolbars, and Work Tray strips are not this family.
[[nodiscard]] auto PanelHeader(const dgui::Context& context, dgui::Canvas& canvas,
                                   const PanelHeaderDesc& desc)
    -> Result<PanelHeaderResult>;

} // namespace duct::editor_widgets
