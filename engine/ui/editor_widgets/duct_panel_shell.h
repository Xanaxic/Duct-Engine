#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_id.h"
#include <cstdint>
#include <string_view>

namespace duct::editor_widgets {

enum class DuctPanelHeaderKind : std::uint8_t {
    Inspector,
    Workspace,
};

struct DuctPanelHeaderDesc {
    dgui::DguiId id{};
    dgui::DguiRect rect{};
    DuctPanelHeaderKind kind = DuctPanelHeaderKind::Inspector;
    std::string_view title{};
    float scale = 1.0F;
};

struct DuctPanelHeaderResult {};

struct DuctHeaderDropShadowDesc {
    dgui::DguiRect headerRect{};
    float scale = 1.0F;
};

/// Draws the shared downward-fading edge shadow used below top chrome. This is a visual recipe
/// shared by separate Header, Tab, and Toolbar families; it does not make those controls one
/// family.
[[nodiscard]] auto DrawDuctHeaderDropShadow(const dgui::DguiContext& context,
                                            dgui::DguiCanvas& canvas,
                                            const DuctHeaderDropShadowDesc& desc) -> Result<void>;

/// Draws one ordinary panel header. Catalog PanelHeader is pending, so regional pixels stay as
/// they are: Inspector keeps title + more glyph; Workspace keeps chrome and optional title.
/// Hierarchy tabs, Console/Asset toolbars, and Work Tray strips are not this family.
[[nodiscard]] auto DuctPanelHeader(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                   const DuctPanelHeaderDesc& desc)
    -> Result<DuctPanelHeaderResult>;

} // namespace duct::editor_widgets
